// SPDX-License-Identifier: GPL-2.0-or-later
#include "live_effects/lpe-powergradient.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <limits>
#include <set>
#include <2geom/bezier-curve.h>

#include "document.h"
#include "path/path-outline.h"
#include "svg/svg.h"
#include "xml/repr.h"
#include "display/curve.h"
#include "display/nr-style.h"
#include "helper/geom.h"
#include "object/sp-linear-gradient.h"
#include "object/sp-path.h"
#include "style.h"
#include <glibmm/i18n.h>

namespace Inkscape::LivePathEffect {
namespace {

enum Mapping : unsigned { ALONG, MIRRORED, ACROSS };
Util::EnumData<unsigned> const modes[] = {
    {ALONG, N_("Along the path"), "along"},
    {MIRRORED, N_("Center to both edges"), "center"},
    {ACROSS, N_("Edge to edge"), "across"}
};
Util::EnumDataConverter<unsigned> const converter(modes, std::size(modes));

using Geom::Point;
using Line = std::vector<Point>;
using Outline = std::vector<Line>;
using Color = std::array<double, 4>;
struct Stop { double offset; Color rgba; };
using Ramp = std::vector<Stop>;

// A bound on turning, independent of zoom, also resolves the normals on small bends.
bool flatten(Line &out, Point a, Point b, Point c, Point d, unsigned depth)
{
    if (out.size() >= 4096) return false;
    auto chord = d - a;
    auto length = Geom::L2(chord);
    auto parallel = [&](Point v) {
        return Geom::L2(v) < 1e-10 || Geom::dot(v, chord) > 0.99985 * length * Geom::L2(v);
    };
    if (depth == 14 || (parallel(b-a) && parallel(c-b) && parallel(d-c))) {
        if (length > 1e-10) out.push_back(d);
        return true;
    }
    auto ab = (a+b)/2, bc = (b+c)/2, cd = (c+d)/2;
    auto left = (ab+bc)/2, right = (bc+cd)/2, mid = (left+right)/2;
    return flatten(out, a, ab, left, mid, depth+1) &&
           flatten(out, mid, right, cd, d, depth+1);
}

Line polyline(Geom::PathVector const &paths)
{
    if (paths.size() != 1 || paths.front().empty()) return {};
    auto curves = pathv_to_linear_and_cubic_beziers(paths);
    Line line{curves.front().initialPoint()};
    for (auto const &curve : curves.front()) {
        if (auto cubic = dynamic_cast<Geom::CubicBezier const *>(&curve)) {
            if (!flatten(line, (*cubic)[0], (*cubic)[1], (*cubic)[2], (*cubic)[3], 0)) return {};
        } else if (Geom::L2(curve.finalPoint() - line.back()) > 1e-10) {
            line.push_back(curve.finalPoint());
        }
        if (line.size() > 4096) return {};
    }
    return line;
}

// PowerStroke offsets the same spine in both directions. At a crossing,
// the nearest boundary can belong to the other pass. Match opposite hits
// by symmetry, tangent alignment and continuity along this traversal.
std::pair<double, double> widths(Outline const &contours, Point p, Point normal, double previous)
{
    struct Hit { double width, alignment; };
    std::vector<Hit> negative, positive;
    for (auto const &outline : contours) {
        for (size_t i = 1; i < outline.size(); ++i) {
            auto a = outline[i-1] - p, edge = outline[i] - outline[i-1];
            auto denom = Geom::cross(edge, normal);
            if (std::abs(denom) < 1e-12) continue;
            double t = -Geom::cross(a, normal) / denom;
            if (t < -1e-8 || t > 1.00000001) continue;
            double w = Geom::dot(a + t*edge, normal);
            Hit hit{std::abs(w), std::abs(denom) / Geom::L2(edge)};
            if (w <= 0) negative.push_back(hit);
            if (w >= 0) positive.push_back(hit);
        }
    }
    double best = std::numeric_limits<double>::infinity();
    std::pair<double,double> result{best, best};
    if (negative.size() > 64 || positive.size() > 64) return result;
    for (auto l : negative) {
        for (auto r : positive) {
            double mean = (l.width+r.width)/2;
            double score = std::abs(l.width-r.width) + mean*(0.02 + 0.15*(2-l.alignment-r.alignment));
            if (previous >= 0) score += 0.2*std::abs(mean-previous);
            if (score < best) {
                best = score;
                result = {l.width, r.width};
            }
        }
    }
    return result;
}

struct Section {
    double u;
    Point center, normal;
    double neg, pos;
    Point tip{0, 0};

    Point at(double v) const {
        return center + (v * normal + std::abs(v) * tip) * (v < 0 ? neg : pos);
    }
};

using Strip = std::vector<Section>;
using Caps = std::array<int, 2>;
constexpr double bleed = 1.02;

Strip sections(Line const &spine, bool closed, Outline const &outline, double radius,
               Caps caps, Ramp const &ramp, unsigned mode)
{
    std::vector<double> distance{0};
    Line tangents;
    for (size_t i = 1; i < spine.size(); ++i) {
        auto delta = spine[i] - spine[i-1];
        distance.push_back(distance.back() + Geom::L2(delta));
        tangents.push_back(Geom::unit_vector(delta));
    }
    double length = distance.back();
    if (!(length > 0) || !std::isfinite(length)) return {};
    Line normals;
    std::vector<double> miters;
    std::set<double> stations{0, 1};
    for (size_t i = 0; i < spine.size(); ++i) {
        auto a = tangents[i ? i-1 : 0], b = tangents[std::min(i, tangents.size()-1)];
        if (closed && (i == 0 || i+1 == spine.size())) {
            a = tangents.back();
            b = tangents.front();
        }
        if (Geom::L2(a+b) < 0.1) return {};
        auto tangent = Geom::unit_vector(a+b);
        normals.emplace_back(-tangent.y(), tangent.x());
        miters.push_back(2 / Geom::L2(a+b));
        stations.insert(distance[i] / length);
    }
    if (mode == ALONG) {
        for (auto const &stop : ramp) stations.insert(stop.offset);
    }
    // Straight segments of PowerStroke can still change width.
    if (!outline.empty()) {
        for (int i = 1; i < 192; ++i) stations.insert(i / 192.);
    }
    Strip result;
    for (auto u : stations) {
        double s = u * length;
        auto end = std::lower_bound(distance.begin()+1, distance.end(), s);
        size_t i = std::min<size_t>(end - distance.begin(), distance.size()-1);
        double t = (s-distance[i-1]) / (distance[i]-distance[i-1]);
        auto p = (1-t)*spine[i-1] + t*spine[i];
        // A corner uses the bisector only at the join. Stops inside straight
        // segments must keep the segment's own normal.
        auto tangent = tangents[i-1];
        auto perpendicular = Point(-tangent.y(), tangent.x());
        bool first = t < 1e-9, last = t > 1-1e-9;
        auto n0 = first || miters[i-1] < 1.001 ? normals[i-1] : perpendicular;
        auto n1 = last || miters[i] < 1.001 ? normals[i] : perpendicular;
        auto n = Geom::unit_vector((1-t)*n0 + t*n1);
        double left = radius * (first ? miters[i-1] : last ? miters[i] : 1), right = left;
        if (!outline.empty()) {
            // Approach endpoints from inside so a butt cap isn't mistaken for a side.
            auto delta = u == 0 ? tangents.front() : u == 1 ? -tangents.back() : Point(0,0);
            double previous = result.empty() ? -1 : (result.back().neg + result.back().pos)/2;
            std::tie(left, right) = widths(outline, closed ? p : p + delta * (length*1e-7), n, previous);
            if (!std::isfinite(left + right)) return {};
        }
        result.push_back({u, p, n, left, right});
    }

    if (!closed) {
        for (bool start : {true, false}) {
            int cap = caps[start ? 0 : 1];
            if (cap == SP_STROKE_LINECAP_BUTT) continue;
            auto base = start ? result.front() : result.back();
            auto direction = start ? -tangents.front() : tangents.back();
            bool radial = cap == SP_STROKE_LINECAP_ROUND && mode == MIRRORED;
            int steps = radial ? 16 : 1;
            for (int i = 1; i <= steps; ++i) {
                auto sec = base;
                if (radial) {
                    double angle = M_PI_2 * i / steps;
                    sec.normal *= std::cos(angle);
                    sec.tip = direction * std::sin(angle);
                } else {
                    sec.center += direction * (1.05 * std::max(base.neg, base.pos));
                }
                if (start) result.insert(result.begin(), sec);
                else result.push_back(sec);
            }
        }
    }
    return result;
}

Color sample(Ramp const &ramp, double u, bool lower)
{
    // At coincident stops each patch takes the color on its own side of the jump.
    auto b = std::lower_bound(ramp.begin(), ramp.end(), u,
                              [](Stop const &s, double x) { return s.offset < x; });
    if (!lower) while (b != ramp.end() && b->offset == u) ++b;
    if (b == ramp.begin()) return b->rgba;
    if (b == ramp.end()) return ramp.back().rgba;
    auto const &a = *(b-1);
    double t = (u - a.offset) / (b->offset - a.offset);
    Color color;
    for (size_t k = 0; k < 4; ++k) color[k] = std::lerp(a.rgba[k], b->rgba[k], t);
    return color;
}

// This snapshot belongs to a drawing, never to the SVG document. No references
// to live objects cross the boundary to the rendering thread.
class Ribbon final : public DrawingPaintServer {
public:
    Strip strip;
    Ramp ramp;
    std::vector<double> rows;
    unsigned mode;

    double coordinate(double u, double v) const {
        if (mode == ALONG) return u;
        return mode == MIRRORED ? std::abs(v) : (1+v)/2;
    }

    cairo_pattern_t *create_pattern(cairo_t *, Geom::OptRect const &, double opacity) const override
    {
        auto mesh = cairo_pattern_create_mesh();
        for (size_t i = 1; i < strip.size(); ++i) {
            auto const &a = strip[i-1], &b = strip[i];
            for (size_t j = 1; j < rows.size(); ++j) {
                double v = rows[j-1], w = rows[j];
                double mid = coordinate((a.u+b.u)/2, (v+w)/2);
                cairo_mesh_pattern_begin_patch(mesh);
                auto corner = [&](unsigned k, Section const &section, double row) {
                    auto p = section.at(row);
                    if (k == 0) cairo_mesh_pattern_move_to(mesh, p.x(), p.y());
                    else cairo_mesh_pattern_line_to(mesh, p.x(), p.y());
                    double u = coordinate(section.u, row);
                    auto c = sample(ramp, u, mid < u);
                    cairo_mesh_pattern_set_corner_color_rgba(mesh, k, c[0], c[1], c[2], c[3]*opacity);
                };
                corner(0, a, v);
                corner(1, b, v);
                corner(2, b, w);
                corner(3, a, w);
                cairo_mesh_pattern_end_patch(mesh);
            }
        }
        return mesh;
    }
};

} // namespace

LPEPowerGradient::LPEPowerGradient(LivePathEffectObject *object)
    : Effect(object)
    , mapping(_("Direction"), _("Map stops by length or local width"), "mapping",
              converter, &wr, this, ALONG, false)
    , reverse(_("Reverse colors"), _("Swap the ends of the gradient"), "reverse", &wr, this)
    , instructions(_("Gradient tool"), "", "message", &wr, this,
                   _("Edit the linear gradient on the stroke. After Power stroke, edit its fill gradient."))
{
    registerParameter(&mapping);
    registerParameter(&reverse);
    registerParameter(&instructions);
}

void LPEPowerGradient::doOnRemove(SPLPEItem const *)
{
    // The editor unlinks the effect before rewriting inkscape:path-effect.
    sp_lpe_item->requestDisplayUpdate(SP_OBJECT_MODIFIED_FLAG | SP_OBJECT_STYLE_MODIFIED_FLAG);
}

void LPEPowerGradient::applyPaint(SPStyle const &style, NRStyleData &drawing)
{
    auto path = dynamic_cast<SPPath *>(style.object);
    if (!path || !path->curve() || !path->hasPathEffectOfType(POWERGRADIENT)) return;

    auto stack = path->getPathEffects();
    std::erase_if(stack, [](Effect const *e) { return !e->isVisible(); });
    if (stack.empty()) return;
    auto effect = dynamic_cast<LPEPowerGradient const *>(stack.back());
    if (!effect) return;
    auto stroke = std::find_if(stack.begin(), stack.end(), [](Effect const *e) {
        return e->effectType() == POWERSTROKE;
    });
    bool variable = stroke != stack.end();
    if (variable && std::distance(stroke, stack.end()) != 2) return;

    // The normal drawing style has already resolved links and built the stop vector.
    auto gradient = dynamic_cast<SPLinearGradient const *>(
        variable ? style.getFillPaintServer() : style.getStrokePaintServer());
    if (!gradient || gradient->vector.stops.size() < 2 || gradient->vector.stops.size() > 256) return;
    if (!variable && (style.vector_effect.stroke || !(drawing.stroke_width > 0))) return;

    auto spine = &path->curve()->get_pathvector();
    Outline outline;
    if (variable) {
        // A closed PowerStroke has two boundaries. Connecting them would
        // introduce a false intersection and collapse the seam to zero width.
        if (spine->empty() || spine->size() > 2) return;
        for (auto const &contour : *spine) {
            auto line = polyline(Geom::PathVector(contour));
            if (line.size() < 3) return;
            if (line.front() != line.back()) line.push_back(line.front());
            outline.push_back(std::move(line));
        }
        // A cached d can be displayed on load before the stack is evaluated.
        if (stroke == stack.begin() && path->curveBeforeLPE()) {
            spine = &path->curveBeforeLPE()->get_pathvector();
        } else {
            if ((*stroke)->getCurrentShape() != path || (*stroke)->pathvector_after_effect != *spine) return;
            spine = &(*stroke)->pathvector_before_effect;
        }
    }
    if (spine->size() != 1) return;
    bool closed = spine->front().closed();
    if (variable && outline.size() != (closed ? 2u : 1u)) return;
    auto points = polyline(*spine);
    if (points.size() < 2) return;

    auto paint = std::make_unique<Ribbon>();
    paint->mode = effect->mapping;
    auto &ramp = paint->ramp;
    for (auto const &stop : gradient->vector.stops) {
        float rgb[3];
        stop.color.get_rgb_floatv(rgb);
        ramp.push_back({stop.offset, {rgb[0], rgb[1], rgb[2], stop.opacity}});
    }
    if (effect->reverse) {
        std::reverse(ramp.begin(), ramp.end());
        for (auto &s : ramp) s.offset = 1 - s.offset;
    }

    // Overscan is clipped by the actual stroke/outline. Hold the end colors
    // outside the nominal edges to avoid a transparent antialiasing seam.
    std::set<double> rows{-bleed, bleed};
    for (auto const &s : ramp) {
        if (paint->mode == MIRRORED) rows.insert({-s.offset, s.offset});
        if (paint->mode == ACROSS) rows.insert(2*s.offset - 1);
    }
    paint->rows.assign(rows.begin(), rows.end());
    Caps caps{style.stroke_linecap.computed, style.stroke_linecap.computed};
    if (variable && !closed) {
        auto cap = [&](char const *key) {
            auto value = (*stroke)->getRepr()->attribute(key);
            if (!g_strcmp0(value, "round")) return SP_STROKE_LINECAP_ROUND;
            if (!g_strcmp0(value, "square") || !g_strcmp0(value, "peak")) return SP_STROKE_LINECAP_SQUARE;
            return SP_STROKE_LINECAP_BUTT;
        };
        caps = {cap("start_linecap_type"), cap("end_linecap_type")};
    }
    paint->strip = sections(points, closed, outline, drawing.stroke_width/2, caps, ramp, paint->mode);
    if (paint->strip.empty() || paint->strip.size()*rows.size() > 32000) return;
    (variable ? drawing.fill : drawing.stroke).server = std::move(paint);
}

namespace {

XML::Node *child(XML::Node *parent, char const *tag)
{
    auto node = parent->document()->createElement(tag);
    parent->appendChild(node);
    GC::release(node);
    return node;
}

std::string rgb(Color const &c)
{
    char value[8];
    auto byte = [](double x) { return unsigned(std::round(255 * std::clamp(x, 0., 1.))); };
    std::snprintf(value, sizeof(value), "#%02x%02x%02x", byte(c[0]), byte(c[1]), byte(c[2]));
    return value;
}

// All slices share one stop vector. Only the user-space gradient axes vary.
void writeStops(XML::Node *vector, Ribbon const &paint)
{
    auto append = [&](double u, Color const &c) {
        auto stop = child(vector, "svg:stop");
        stop->setAttributeSvgDouble("offset", u);
        stop->setAttribute("stop-color", rgb(c));
        stop->setAttributeSvgDouble("stop-opacity", c[3]);
    };
    if (paint.mode == MIRRORED) {
        for (auto it = paint.ramp.rbegin(); it != paint.ramp.rend(); ++it) {
            if (it->offset > 0) append((1-it->offset)/2, it->rgba);
        }
    }
    for (auto const &s : paint.ramp) append(paint.mode == MIRRORED ? (1+s.offset)/2 : s.offset, s.rgba);
}

void writeSlices(XML::Node *layer, XML::Node *defs, std::string const &prefix, Ribbon const &paint)
{
    auto vector = child(defs, "svg:linearGradient");
    vector->setAttribute("id", prefix);
    writeStops(vector, paint);
    for (size_t i = 1; i < paint.strip.size(); ++i) {
        auto const &a = paint.strip[i-1], &b = paint.strip[i];
        auto start = a.at(-bleed), end = a.at(bleed);
        auto next = b.at(-bleed), far = b.at(bleed);
        // Split a mirrored round cap into two fans. Their common apex is
        // the center of the cap and their color runs radially outward.
        bool fan = a.center == b.center;
        for (int side = 0; side < (fan ? 2 : 1); ++side) {
            Point p, q;
            if (fan) {
                start = next = a.center;
                end = a.at(side ? bleed : -bleed);
                far = b.at(side ? bleed : -bleed);
                p = a.center;
                q = (a.at(side ? 1 : -1) + b.at(side ? 1 : -1))/2;
                p = 2*p - q; // center is the middle of the mirrored ramp
            } else if (paint.mode == ALONG) {
                double du = b.u-a.u;
                if (du > 1e-10) {
                    auto axis = (b.center-a.center)/du;
                    p = a.center - a.u*axis;
                    q = p + axis;
                } else {
                    // Constant color beyond either endpoint.
                    auto axis = b.center-a.center;
                    p = a.u == 0 ? b.center + axis : a.center - 2*axis;
                    q = p + axis;
                }
            } else {
                p = (a.at(-1)+b.at(-1))/2;
                q = (a.at(1)+b.at(1))/2;
            }
            if (Geom::L2(q-p) < 1e-10) continue;
            auto id = prefix + "-" + std::to_string(2*i+side);
            auto gradient = child(defs, "svg:linearGradient");
            gradient->setAttribute("id", id);
            gradient->setAttribute("xlink:href", "#" + prefix);
            gradient->setAttribute("gradientUnits", "userSpaceOnUse");
            gradient->setAttributeSvgDouble("x1", p.x());
            gradient->setAttributeSvgDouble("y1", p.y());
            gradient->setAttributeSvgDouble("x2", q.x());
            gradient->setAttributeSvgDouble("y2", q.y());

            // Slight overlap prevents adjacent antialiased edges from showing
            // the background. The real stroke outline clips the outer edges.
            auto extend = [](Point x, Point y) {
                auto v = x-y;
                return x + v * std::min(0.5, 1.5/std::max(1e-9, Geom::L2(v)));
            };
            Geom::Path tile(extend(start, next));
            tile.appendNew<Geom::LineSegment>(extend(next, start));
            tile.appendNew<Geom::LineSegment>(extend(far, end));
            tile.appendNew<Geom::LineSegment>(extend(end, far));
            tile.close();
            auto slice = child(layer, "svg:path");
            slice->setAttribute("d", sp_svg_write_path(tile));
            slice->setAttribute("fill", "url(#" + id + ")");
        }
    }
}

// Interpolate a cubic through both ends and the one-third and two-thirds
// samples. Parameterize by path distance to preserve the color progression.
// Mirrored round caps have constant distance and uniform angular samples.
struct MeshSpan {
    Strip const &strip;
    size_t a, b;

    double time(size_t i) const {
        double length = strip[b].u - strip[a].u;
        return length ? (strip[i].u - strip[a].u) / length : double(i-a) / (b-a);
    }

    Geom::CubicBezier curve(double v) const {
        auto point = [&](double t) {
            size_t i = a+1;
            while (i < b && time(i) < t) ++i;
            double f = (t - time(i-1)) / (time(i) - time(i-1));
            return (1-f)*strip[i-1].at(v) + f*strip[i].at(v);
        };
        auto p = strip[a].at(v), q = strip[b].at(v);
        auto m = point(1./3), n = point(2./3);
        return Geom::CubicBezier(p, (18*m - 9*n - 5*p + 2*q)/6,
                                    (18*n - 9*m - 5*q + 2*p)/6, q);
    }

    bool fits() const {
        if (b == a+1) return true;
        // Sections are piecewise linear across the width. Testing both
        // extremes and the center bounds the error for all intervening stops.
        for (double v : {-bleed, 0., bleed}) {
            auto side = curve(v);
            for (size_t i = a+1; i <= b; ++i) {
                double tol = std::min(0.25, 0.006 * std::min(strip[i].neg, strip[i].pos));
                auto p = strip[i].at(v);
                auto mid = (strip[i-1].at(v) + p)/2;
                if (Geom::L2(side.pointAt(time(i)) - p) > tol ||
                    Geom::L2(side.pointAt((time(i-1)+time(i))/2) - mid) > tol) return false;
            }
        }
        return true;
    }
};

std::vector<size_t> meshSections(Ribbon const &paint)
{
    auto const &s = paint.strip;
    std::set<double> stops;
    if (paint.mode == ALONG) {
        for (auto const &stop : paint.ramp) stops.insert(stop.offset);
    }
    std::vector<size_t> result{0};
    // Never span a ramp stop or the junction between a cap and the path.
    auto subdivide = [&](auto &&self, size_t a, size_t b) -> void {
        if (MeshSpan{s, a, b}.fits()) {
            result.push_back(b);
        } else {
            size_t mid = (a+b)/2;
            self(self, a, mid);
            self(self, mid, b);
        }
    };
    for (size_t i = 1; i+1 < s.size(); ++i) {
        bool before = s[i-1].u == s[i].u, after = s[i].u == s[i+1].u;
        if (before != after || (!before && stops.count(s[i].u))) {
            subdivide(subdivide, result.back(), i);
        }
    }
    subdivide(subdivide, result.back(), s.size()-1);
    return result;
}

std::string meshPoint(Point p)
{
    return sp_svg_number_write_de(p.x(), 10, -8) + "," + sp_svg_number_write_de(p.y(), 10, -8);
}

struct MeshKnot {
    size_t index;
    bool lower;
};

// Mesh neighbors share their corner colors. Give coincident stops a
// zero-width transition patch so both sides of a hard edge retain their color.
template <typename Coordinate>
std::vector<MeshKnot> meshKnots(size_t size, Ramp const &ramp, Coordinate at)
{
    std::vector<MeshKnot> result;
    for (size_t i = 0; i < size; ++i) {
        double u = at(i);
        bool incoming = i && at(i-1) < u;
        bool outgoing = i+1 < size && at(i+1) < u;
        if (i && i+1 < size && incoming != outgoing &&
            sample(ramp, u, incoming) != sample(ramp, u, outgoing)) {
            result.push_back({i, incoming});
        }
        result.push_back({i, i+1 < size ? outgoing : incoming});
    }
    return result;
}

void writeMesh(XML::Node *defs, std::string const &id, Ribbon const &paint)
{
    auto const &strip = paint.strip;
    auto const indices = meshSections(paint);
    auto const &width = paint.rows;
    // Inkscape paints row by row. Advancing one section per row keeps the
    // later pass above the earlier one across the full width of a crossing.
    auto rows = meshKnots(indices.size(), paint.ramp, [&](size_t i) {
        return paint.coordinate(strip[indices[i]].u, 0);
    });
    auto cols = meshKnots(width.size(), paint.ramp, [&](size_t j) {
        return paint.coordinate(0, width[j]);
    });
    auto mesh = child(defs, "svg:meshgradient");
    mesh->setAttribute("id", id);
    mesh->setAttribute("gradientUnits", "userSpaceOnUse");
    auto start = strip.front().at(width.front());
    mesh->setAttributeSvgDouble("x", start.x());
    mesh->setAttributeSvgDouble("y", start.y());
    for (size_t i = 0; i+1 < rows.size(); ++i) {
        MeshSpan span{strip, indices[rows[i].index], indices[rows[i+1].index]};
        auto row = child(mesh, "svg:meshrow");
        for (size_t j = 0; j+1 < cols.size(); ++j) {
            auto patch = child(row, "svg:meshpatch");
            auto corner = [&](unsigned r, unsigned c, unsigned next_r, unsigned next_c) {
                auto const si = r ? span.b : span.a;
                auto const &[wj, lower_v] = cols[j+c];
                auto start = strip[si].at(width[wj]);
                auto end = strip[next_r ? span.b : span.a].at(width[cols[j+next_c].index]);
                auto stop = child(patch, "svg:stop");
                if (r != next_r && span.b > span.a+1) {
                    auto side = span.curve(width[wj]);
                    stop->setAttribute("path", "c " + meshPoint(side[r ? 2 : 1] - start) + " " +
                                       meshPoint(side[r ? 1 : 2] - start) + " " + meshPoint(end - start));
                } else {
                    stop->setAttribute("path", "l " + meshPoint(end - start));
                }
                if ((!r && i) || (!c && j)) return; // color owned by the adjacent patch
                double u = paint.coordinate(strip[si].u, width[wj]);
                auto color = sample(paint.ramp, u, paint.mode == ALONG ? rows[i+r].lower : lower_v);
                stop->setAttribute("stop-color", rgb(color));
                stop->setAttributeSvgDouble("stop-opacity", color[3]);
            };
            if (!i) corner(0, 0, 0, 1);
            corner(0, 1, 1, 1);
            corner(1, 1, 1, 0);
            if (!j) corner(1, 0, 0, 0);
        }
    }
}

void writeMeshPath(XML::Node *group, XML::Node *defs, std::string const &prefix,
                   SPPath *path, Ribbon const &paint, bool variable)
{
    auto id = prefix + "-mesh";
    writeMesh(defs, id, paint);
    auto shape = child(group, "svg:path");
    shape->setAttribute("d", sp_svg_write_path(path->curve()->get_pathvector()));
    // Keep an ordinary stroke on its original centerline. PowerStroke already
    // supplied its final outline, so bake that outline with the mesh as fill.
    auto css = sp_css_attr_from_style(path->style, SP_STYLE_FLAG_ALWAYS);
    for (auto key : {"fill", "fill-opacity", "fill-rule", "stroke", "stroke-opacity", "stroke-width",
                     "stroke-linecap", "stroke-linejoin", "stroke-miterlimit", "stroke-dasharray",
                     "stroke-dashoffset", "paint-order"}) {
        if (auto val = sp_repr_css_property(css, key, nullptr)) shape->setAttribute(key, val);
    }
    sp_repr_css_attr_unref(css);
    shape->setAttribute(variable ? "fill" : "stroke", "url(#" + id + ")");
}

void writePortable(XML::Node *group, XML::Node *defs, std::string const &prefix, SPPath *path,
                   Ribbon const &paint, bool variable, NRStyleData const &drawing,
                   Geom::PathVector const &fill, Geom::PathVector const &outline)
{
    auto clip = child(defs, "svg:clipPath");
    clip->setAttribute("id", prefix + "-clip");
    auto boundary = child(clip, "svg:path");
    boundary->setAttribute("d", sp_svg_write_path(outline));
    if (variable && drawing.fill_rule == CAIRO_FILL_RULE_EVEN_ODD) {
        boundary->setAttribute("clip-rule", "evenodd");
    }
    if (!variable && !path->style->fill.isNone()) {
        auto interior = child(group, "svg:path");
        auto css = sp_css_attr_from_style(path->style, SP_STYLE_FLAG_ALWAYS);
        interior->setAttribute("d", sp_svg_write_path(fill));
        for (auto key : {"fill", "fill-opacity", "fill-rule"}) {
            if (auto val = sp_repr_css_property(css, key, nullptr)) interior->setAttribute(key, val);
        }
        sp_repr_css_attr_unref(css);
    }
    auto layer = child(group, "svg:g");
    layer->setAttribute("clip-path", "url(#" + prefix + "-clip)");
    layer->setAttributeSvgDouble("opacity", variable ? drawing.fill.opacity : drawing.stroke.opacity);
    writeSlices(layer, defs, prefix, paint);
}

} // namespace

SPLPEItem *LPEPowerGradient::flatten(SPLPEItem *item, Output output)
{
    auto path = dynamic_cast<SPPath *>(item);
    if (!path || !path->curve()) return item;
    NRStyleData drawing(path->style);
    auto paint = dynamic_cast<Ribbon *>(drawing.stroke.server.get());
    bool variable = !paint;
    if (variable) paint = dynamic_cast<Ribbon *>(drawing.fill.server.get());
    if (!paint) {
        g_warning("Power Gradient needs a supported path and a linear gradient to flatten.");
        return item;
    }

    Geom::PathVector fill, stroke;
    auto const &outline = variable ? fill : stroke;
    if (output == Output::Portable && (!item_find_paths(path, fill, stroke, true) || outline.empty())) {
        return item;
    }
    auto doc = path->document;
    auto repr = path->getRepr();
    auto parent = repr->parent();
    auto id = path->getId() ? std::string(path->getId()) : doc->generate_unique_id("g");
    auto prefix = doc->generate_unique_id("powerGradient");
    auto group = doc->getReprDoc()->createElement("svg:g");
    for (auto key : {"transform", "inkscape:label", "mask", "clip-path", "filter"}) {
        if (auto val = repr->attribute(key)) group->setAttribute(key, val);
    }
    group->setAttributeSvgDouble("opacity", SP_SCALE24_TO_FLOAT(path->style->opacity.value));
    group->setAttribute("stroke", "none");
    auto defs = child(group, "svg:defs");
    if (output == Output::Mesh) {
        writeMeshPath(group, defs, prefix, path, *paint, variable);
    } else {
        writePortable(group, defs, prefix, path, *paint, variable, drawing, fill, outline);
    }

    // Finish building the replacement before changing the live item.
    parent->addChildAtPos(group, repr->position());
    auto result = dynamic_cast<SPLPEItem *>(doc->getObjectByRepr(group));
    GC::release(group);
    if (!result) {
        parent->removeChild(group);
        return item;
    }
    path->removeAllPathEffects(true);
    path->deleteObject(false);
    group->setAttribute("id", id);
    return result;
}

} // namespace Inkscape::LivePathEffect
