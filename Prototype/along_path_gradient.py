#!/usr/bin/env python3
"""Path Gradients for Inkscape 1.4. Requires Python 3 and lxml.
Build a mesh in the object's own coordinates without replacing its geometry.
"""
import argparse
import bisect
import json
import math
import re
import sys
import uuid
from functools import lru_cache
from lxml import etree as ET

SVG = "{http://www.w3.org/2000/svg}"
INK = "{http://www.inkscape.org/namespaces/inkscape}"
XL = "{http://www.w3.org/1999/xlink}"
NUM = r"[-+]?(?:\d+\.?\d*|\.\d+)(?:[Ee][-+]?\d+)?"
TAU = 2 * math.pi


def unit(v):
    return v / abs(v) if abs(v) > 1e-15 else 0j


def dot(a, b):
    return a.real * b.real + a.imag * b.imag


def cubic_points(a, b, c, d, depth=0):
    """Adaptive de Casteljau subdivision. Bound turning as well as flatness."""
    chord = d - a
    directions = [unit(v) for v in (b-a, c-b, d-c) if abs(v) > 1e-13]
    if (depth >= 17 or not directions or
            all(abs(x-unit(chord)) < 0.010 for x in directions)):
        yield d
        return
    ab, bc, cd = (a+b)/2, (b+c)/2, (c+d)/2
    u, v = (ab+bc)/2, (bc+cd)/2
    m = (u+v)/2
    yield from cubic_points(a, ab, u, m, depth+1)
    yield from cubic_points(m, v, cd, d, depth+1)


def arc_points(a, rx, ry, rotation, large, sweep, b):
    """SVG ellipse endpoint to center conversion."""
    rx, ry = abs(rx), abs(ry)
    if not rx or not ry or a == b:
        yield b
        return
    angle = math.radians(rotation)
    rot = complex(math.cos(angle), math.sin(angle))
    h = (a-b) / (2*rot)
    z = complex(h.real/rx, h.imag/ry)
    scale = max(1., abs(z))
    z, rx, ry = z/scale, rx*scale, ry*scale
    k = math.sqrt(max(0, 1 / abs(z)**2 - 1))
    center = z * 1j * (k if large == sweep else -k)
    a0 = math.atan2((z-center).imag, (z-center).real)
    a1 = math.atan2((-z-center).imag, (-z-center).real)
    span = (a1-a0) % TAU
    if not sweep:
        span -= TAU
    count = max(2, math.ceil(abs(span)/0.006))
    for i in range(1, count):
        phi = a0 + span*i/count
        yield (a+b)/2 + rot*complex(rx*(center.real+math.cos(phi)),
                                    ry*(center.imag+math.sin(phi)))
    yield b


def contours(d):
    """Read absolute/relative SVG path data, including repeated commands."""
    tokens = re.findall(NUM + r"|[A-Za-z]", d)
    i = 0
    cmd, prev = "", ""
    p = handle = 0j
    path = []
    while i < len(tokens):
        if tokens[i].isalpha():
            cmd = tokens[i]
            i += 1
        op = cmd.upper()
        if op == "Z" and path:
            p = path[0]
            yield path + [p], True
            path, cmd, prev = [], "", ""
            continue
        if op not in ("M","L","H","V","C","S","Q","T","A"):
            raise ValueError("Unsupported or incomplete SVG path command.")
        count = dict(M=2,L=2,H=1,V=1,C=6,S=4,Q=4,T=2,A=7)[op]
        if op == "A":
            for j in (i+3, i+4):
                if j < len(tokens) and len(tokens[j]) > 1 and tokens[j][0] in "01":
                    tokens[j:j+1] = [tokens[j][0], tokens[j][1:]]
        v = [float(x) for x in tokens[i:i+count]]
        if len(v) != count or not all(math.isfinite(x) for x in v):
            raise ValueError("Incomplete or invalid path coordinates.")
        i += count
        base = p if cmd.islower() else 0j
        q = (complex(v[0]+base.real, p.imag) if op == "H" else
             complex(p.real, v[0]+base.imag) if op == "V" else
             base + complex(*v[-2:]))
        if op == "M":
            if path:
                yield path, False
            path = [q]
            cmd = "l" if cmd.islower() else "L"
        elif op in ("C","S","Q","T"):
            if op in ("S","T"):
                group = "CS" if op == "S" else "QT"
                b = 2*p-handle if prev and prev in group else p
            else:
                b = base + complex(*v[:2])
            if op in ("C","S"):
                c = handle = base + complex(*v[-4:-2])
            else:
                handle = b
                b, c = (p+2*b)/3, (q+2*b)/3
            path.extend(cubic_points(p,b,c,q))
        elif op == "A":
            path.extend(arc_points(p,*v[:5],q))
        else:
            path.append(q)
        p, prev = q, op
        if len(path) > 150000:
            raise ValueError("This path is too complex. Try a shorter section.")
    if path:
        yield path, False


def style(el, key, fallback=""):
    while el is not None:
        value = el.get(key)
        for decl in el.get("style","").split(";"):
            k, _, v = decl.partition(":")
            if k.strip() == key:
                value = v.strip()
        if value and value != "inherit":
            return value
        el = el.getparent()
    return fallback


def length(s):
    m = re.fullmatch(r"("+NUM+r")([a-z]*)", s.strip())
    units = {"":1,"px":1,"pt":96/72,"pc":16,"in":96,"mm":96/25.4,
             "cm":96/2.54,"q":96/101.6}
    if not m or m[2] not in units:
        raise ValueError("Use an explicit stroke width in document units.")
    return float(m[1])*units[m[2]]


def fraction(x):
    x = x.strip()
    return min(1.,max(0.,float(x[:-1])/100 if x.endswith("%") else float(x)))


def rgba(value):
    value = value.strip().lower()
    basic = dict(red="ff0000", green="008000", blue="0000ff", white="ffffff",
                 black="000000", yellow="ffff00", cyan="00ffff", magenta="ff00ff",
                 transparent="00000000", gray="808080", grey="808080", orange="ffa500")
    if value in basic:
        value = "#" + basic[value]
    if value.startswith("#"):
        h = value[1:]
        if len(h) in (3,4):
            h = "".join(2*x for x in h)
        if len(h) in (6,8):
            return tuple(bytes.fromhex(h if len(h)==8 else h+"ff"))
    if value.startswith(("rgb(", "rgba(")):
        v = re.split(r"[,\s/]+",value[value.index("(")+1:-1].strip())
        if len(v) in (3,4):
            rgb = [255*fraction(x) if x.endswith("%") else float(x) for x in v[:3]]
            return (*rgb, 255*fraction(v[3]) if len(v)==4 else 255)
    raise ValueError("Use RGB gradient stops. Unrecognized color " + value)


def picker(s):
    return tuple((int(s,0) & 0xffffffff).to_bytes(4, "big"))


def read_ramp(el, attr, ids):
    ref = re.match(r"""url\(\s*['"]?#([\w:.-]+)""",style(el,attr))
    g = ids.get(ref[1]) if ref else None
    seen = set()
    while g is not None and g not in seen:
        seen.add(g)
        if g.tag == SVG+"meshgradient" and g.get("data-path-ramp"):
            return json.loads(g.get("data-path-ramp"))
        if g.tag not in (SVG+"linearGradient",SVG+"radialGradient"):
            return None
        stops = []
        for stop in g.findall(SVG+"stop"):
            t = max(stops[-1][0] if stops else 0.,fraction(stop.get("offset","0")))
            r,gc,b,a = rgba(style(stop,"stop-color","#000000"))
            a *= fraction(style(stop,"stop-opacity","1"))
            if stops and t == stops[-1][0]:
                raise ValueError("Use distinct stop positions. Hard color jumps need separate patches.")
            stops.append((t, (r,gc,b,a)))
        if stops:
            if stops[0][0] > 0:
                stops.insert(0,(0,stops[0][1]))
            if stops[-1][0] < 1:
                stops.append((1,stops[-1][1]))
            return stops
        g = ids.get((g.get(XL+"href") or g.get("href") or "").lstrip("#"))
    return None


def color_at(ramp,t):
    for (x,a),(y,b) in zip(ramp,ramp[1:]):
        if t <= y:
            return [u+(v-u)*(t-x)/(y-x) for u,v in zip(a,b)]
    return ramp[-1][1]


def paint(c):
    r,g,b = (max(0,min(255,round(x))) for x in c[:3])
    return f"stop-color:#{r:02x}{g:02x}{b:02x};stop-opacity:{c[3]/255:.8g}"


def intersections(d):
    edges = []
    for path, _ in contours(d):
        for a,b in zip(path, path[1:]+path[:1]):
            if a != b:
                edges.append((a, b-a))
    return edges


def half_width(edges, p, normal, hint):
    """Intersect a normal with the actual PowerStroke outline on both sides."""
    closest = [math.inf, math.inf]
    for a, delta in edges:
        den = delta.real*normal.imag - delta.imag*normal.real
        if abs(den) < 1e-15:
            continue
        q = p-a
        t = (q.real*normal.imag - q.imag*normal.real) / den
        if -1e-8 <= t <= 1.00000001:
            w = dot(t*delta-q, normal)
            side = int(w > 0)
            closest[side] = min(closest[side], abs(w))
    w = min(closest)
    if max(closest) < 1.1*w:
        w = sum(closest)/2
    if not math.isfinite(w) or w > hint*3:
        w = hint
    return max(w, hint*0.00001)


def spine(d):
    parts = list(contours(d))
    if len(parts) != 1:
        raise ValueError("Select one continuous path. Break apart disconnected subpaths first.")
    pts, closed = parts[0]
    p, s = [pts[0]], [0.]
    for x in pts[1:]:
        dist = abs(x-p[-1])
        if dist > 1e-10:
            p.append(x)
            s.append(s[-1]+dist)
    if len(p) < 2:
        raise ValueError("The centerline must have some length.")
    tangent = [unit(b-a) for a,b in zip(p,p[1:])]
    incoming = [tangent[-1] if closed else tangent[0]] + tangent
    outgoing = tangent + [tangent[0] if closed else tangent[-1]]
    joins, normals = set(), []
    for i,(a,b) in enumerate(zip(incoming,outgoing)):
        if abs(a+b) < 0.08:
            raise ValueError("A cusp reverses direction. Split the path at the cusp.")
        if abs(a-b) > 0.05:
            joins.add(s[i]/s[-1])
        normals.append(1j*unit(a+b)*min(4.,2/abs(a+b)))

    def at(t):
        x = t*s[-1]
        i = max(0,min(len(s)-2, bisect.bisect_right(s,x)-1))
        u = (x-s[i])/(s[i+1]-s[i])
        if u <= 1e-9:
            return p[i],normals[i]
        if u >= 1-1e-9:
            return p[i+1],normals[i+1]
        # At a join only the join itself uses the miter direction.
        n0 = normals[i] if s[i]/s[-1] not in joins else 1j*tangent[i]
        n1 = normals[i+1] if s[i+1]/s[-1] not in joins else 1j*tangent[i]
        return p[i]+u*(p[i+1]-p[i]),unit(n0+u*(n1-n0))

    return at, closed, joins, s, p, normals


def sections(node, ps, ramp, along, fine):
    """Produce cross-sections at true stops, corners and adaptive stations."""
    d = node.get(INK+"original-d") if ps is not None else node.get("d")
    if not d:
        raise ValueError("This path is missing its centerline.")
    at, closed, joins, dist, pts, normals = spine(d)
    if ps is not None:
        offsets = [float(y) for _,y in re.findall("("+NUM+r")\s*,\s*("+NUM+")",
                                                   ps.get("offset_points",""))]
        hint = max(map(abs,offsets),default=0)*abs(float(ps.get("scale_width","1")))
        edges = intersections(node.get("d",""))
        if not edges:
            raise ValueError("Save the live PowerStroke in Inkscape before applying.")
        caps = [ps.get(x+"_linecap_type","zerowidth") for x in ("start","end")]
    else:
        hint = length(style(node,"stroke-width","1"))/2
        edges = []
        caps = [style(node,"stroke-linecap","butt")]*2
        if style(node,"vector-effect") == "non-scaling-stroke":
            raise ValueError("Non-scaling strokes are unsupported.")
    if not (hint > 0):
        raise ValueError("Give the path a nonzero width first.")

    @lru_cache(None)
    def frame(t):
        p,n = at(t)
        w = half_width(edges,p,unit(n),hint) if edges else hint
        if edges and (t==0 or t==1) and not closed:
            cap = caps[int(t)]
            if cap == "zerowidth":
                w = hint*0.00001
            else:
                pe,ne = at(0.000002 if t==0 else 0.999998)
                w = half_width(edges,pe,unit(ne),hint)
        return p, n*w

    # Force corners, changes of heading, and any stop on the centerline.
    anchors = {0.,1.,*joins}
    if along:
        anchors.update(t for t,c in ramp)
    last = unit(normals[0])
    for s,n in zip(dist,normals):
        if abs(unit(n)-last) > (0.16 if fine else 0.24):
            anchors.add(s/dist[-1])
            last = unit(n)
    if edges:
        anchors.update(i/32 for i in range(1,32))
    anchors = sorted(anchors)
    chosen = [0.]
    tol = 0.004 if fine else 0.014

    def refine(t0,t1,depth=0):
        p0,w0 = frame(t0)
        p1,w1 = frame(t1)
        split = False
        if depth < 11 and t1-t0 > 1e-8 and t0 not in joins and t1 not in joins:
            for f in (0.5,0.25,0.75):
                t = t0+(t1-t0)*f
                p,w = frame(t)
                err = abs(p-(p0+f*(p1-p0))) + abs(w-(w0+f*(w1-w0)))
                if err > tol * max(abs(w),0.08*hint):
                    split = True
                    break
        if split:
            mid = (t0+t1)/2
            refine(t0,mid,depth+1)
            refine(mid,t1,depth+1)
        elif t1-chosen[-1] > 1e-10:
            chosen.append(t1)
        if len(chosen)>3500:
            raise ValueError("Too many patches. Use Normal detail or split this path.")

    for a,b in zip(anchors,anchors[1:]):
        refine(a,b)
    frames = [(t,*frame(t),0j) for t in chosen]
    if not closed:
        for i in (0,1):
            cap = caps[i]
            t,p,w,_ = frames[-1 if i else 0]
            fwd = (-1j if i else 1j)*w
            add = []
            if cap in ("round","peak","square","round_end"):
                if not along and cap.startswith("round"):
                    for j in range(1,13):
                        a = j*math.pi/24
                        add.append((t,p,w*math.cos(a),fwd*math.sin(a)))
                else:
                    add.append((t,p+1.04*fwd,w,0j))
            frames = frames+add if i else add[::-1]+frames
    return frames


def num(x):
    return format(x,".12g")


def build_mesh(frames, ramp, along, fine):
    # Extra margin avoids a hairline due to finite mesh resolution at the edge.
    pad = 1.025 if fine else 1.055
    if along:
        rows = [-pad,pad]
    else:
        rows = sorted({-pad,pad,*[sign*u for u,c in ramp for sign in (-1,1)]})
    if len(frames)*len(rows) > 24000:
        raise ValueError("Mesh too large. Use fewer stops or split the path.")
    def point(i,j):
        t,p,w,tip = frames[i]
        return p + rows[j]*w + abs(rows[j])*tip
    def color(i,j):
        return paint(color_at(ramp,frames[i][0] if along else min(1.,abs(rows[j]))))
    start = point(0,0)
    mesh = ET.Element(SVG+"meshgradient", id="pathgradient"+uuid.uuid4().hex[:14],
                      x=num(start.real), y=num(start.imag), gradientUnits="userSpaceOnUse")
    mesh.set(INK+"collect","always")
    for j in range(len(rows)-1):
        row = ET.SubElement(mesh,SVG+"meshrow")
        for i in range(len(frames)-1):
            patch = ET.SubElement(row,SVG+"meshpatch")
            corners = [(i,j),(i+1,j),(i+1,j+1),(i,j+1)]
            for k,(x,y) in enumerate(corners):
                if (k==0 and j>0) or (k==3 and i>0):
                    continue
                delta = point(*corners[(k+1)%4])-point(x,y)
                stop = ET.SubElement(patch,SVG+"stop",path=f"l {num(delta.real)},{num(delta.imag)}")
                if (k==0 and i==0) or (k==1 and j==0) or k in (2,3):
                    stop.set("style",color(x,y))
    return mesh


def run(tree, args):
    root = tree.getroot()
    ids = {el.get("id"):el for el in root.iter() if el.get("id")}
    selected = [ids[i] for i in args.id if i in ids]
    paths = [el for el in selected if el.tag == SVG+"path"]
    swatches = [el for el in selected if el.tag == SVG+"rect"]
    if len(paths)!=1 or len(swatches)>1 or len(selected)!=len(paths)+len(swatches):
        raise ValueError("Select one path and optionally a gradient-filled rectangle.")
    node = paths[0]
    effects = []
    for x in node.get(INK+"path-effect","").split(";"):
        if x.strip():
            lpe = ids.get(x.strip().lstrip("#"))
            if lpe is None:
                raise ValueError("A linked path effect is missing.")
            if lpe.get("is_visible","true") not in ("false","0"):
                effects.append(lpe)
    ps = next((e for e in effects if e.get("effect")=="powerstroke"),None)
    if ps is not None and len(effects)>1:
        raise ValueError("This prototype needs PowerStroke as the only active path effect. "
                         "A stacked effect may change the centerline.")
    attr = "fill" if ps is not None else "stroke"
    ramp = None
    if args.source=="auto":
        if swatches:
            ramp = read_ramp(swatches[0],"fill",ids)
            if not ramp:
                raise ValueError("Give the rectangle a linear or radial gradient fill.")
        else:
            ramp = read_ramp(node,attr,ids)
    if not ramp:
        ramp = [(0,picker(args.first)),(1,picker(args.last))]
    saved = json.dumps(ramp,separators=(",",":"))
    if args.reverse.lower() in ("1","true","yes"):
        ramp = [(1-t,c) for t,c in reversed(ramp)]
    along = args.mode=="along"
    fine = args.quality=="fine"
    mesh = build_mesh(sections(node,ps,ramp,along,fine),ramp,along,fine)
    mesh.set("data-path-ramp",saved)
    defs = root.find(SVG+"defs")
    if defs is None:
        defs = ET.Element(SVG+"defs")
        root.insert(0,defs)
    defs.append(mesh)
    # Inkscape collects unused meshes, and keeps any shared by other objects.
    decls = [s for s in node.get("style","").split(";")
             if s.strip() and s.partition(":")[0].strip()!=attr]
    decls.append(f"{attr}:url(#{mesh.get('id')})")
    node.set("style",";".join(decls))


def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--id",action="append",default=[])
    p.add_argument("--selected-nodes",action="append")
    p.add_argument("--mode",choices=["along","across"],default="along")
    p.add_argument("--source",choices=["auto","pair"],default="auto")
    p.add_argument("--first",default="0x0CCEC5FF")
    p.add_argument("--last",default="0x5523C8FF")
    p.add_argument("--reverse",default="false")
    p.add_argument("--quality",choices=["normal","fine"],default="normal")
    p.add_argument("input",nargs="?")
    args = p.parse_args()
    try:
        doc = ET.parse(args.input or sys.stdin.buffer,ET.XMLParser(resolve_entities=False,no_network=True))
        run(doc,args)
        doc.write(sys.stdout.buffer,encoding="utf-8",xml_declaration=True)
    except (ValueError,ET.XMLSyntaxError,OverflowError) as e:
        print("Path Gradients — "+str(e),file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
