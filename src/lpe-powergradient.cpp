// SPDX-License-Identifier: GPL-2.0-or-later
#include "live_effects/lpe-powergradient.h"
#include "live_effects/powergradient-export.h"
#include "live_effects/powergradient-sampling.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <iomanip>
#include <limits>
#include <map>
#include <set>
#include <span>
#include <sstream>
#include <2geom/bezier-curve.h>

#include "document.h"
#include "inkscape.h"
#include "live_effects/lpeobject.h"
#include "path/path-outline.h"
#include "svg/svg.h"
#include "xml/repr.h"
#include "display/curve.h"
#include "display/control/canvas-item-drawing.h"
#include "display/drawing.h"
#include "display/drawing-item.h"
#include "ui/widget/canvas.h"
#include "display/nr-style.h"
#include "helper/geom.h"
#include "object/sp-linear-gradient.h"
#include "object/sp-shape.h"
#include "style.h"
#include "ui/knot/knot-holder.h"
#include "ui/knot/knot-holder-entity.h"
#include <glibmm/i18n.h>

namespace Inkscape::LivePathEffect {
namespace {

using enum LPEPowerGradient::Mapping;
using Output = PowerGradientOutput;
Util::EnumData<unsigned> const modes[] = {
    {ALONG, N_("Along the path"), "along"},
    {MIRRORED, N_("Center to both edges"), "center"},
    {ACROSS, N_("Edge to edge"), "across"},
    {PARALLEL, N_("Parallel gradients"), "parallel"}
};

Util::EnumData<unsigned> const edgeModes[] = {
    {LPEPowerGradient::INDEPENDENT, N_("Independent"), "independent"},
    {LPEPowerGradient::LEFT, N_("Use left for both"), "left"},
    {LPEPowerGradient::RIGHT, N_("Use right for both"), "right"}
};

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

Line polyline(Geom::Path const &path)
{
    if (path.empty()) return {};
    auto curves = pathv_to_linear_and_cubic_beziers(Geom::PathVector(path));
    if (curves.empty()) return {};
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
std::pair<double, double> widths(std::span<Line const> contours, Point p, Point normal, double previous, bool *ambiguous = nullptr)
{
    // A sheared section measures distances across the face, not along
    // the longer ray through the corner. Keep hit scores in those units.
    bool bevel = Geom::dot(normal, normal) > 1 + 1e-12;
    double scale = bevel ? Geom::L2(normal) : 1;
    if (bevel) normal /= scale;
    struct Hit { double width, alignment; int sign; };
    std::vector<Hit> negative, positive;
    for (auto const &outline : contours) {
        for (size_t i = 1; i < outline.size(); ++i) {
            auto a = outline[i-1] - p, edge = outline[i] - outline[i-1];
            auto denom = Geom::cross(edge, normal);
            if (std::abs(denom) < 1e-12) continue;
            // Half-open crossings count a shared vertex just once.
            auto side = Geom::cross(a, normal);
            if (bevel && (side >= 0) == (Geom::cross(outline[i]-p, normal) >= 0)) continue;
            double t = -side / denom;
            if (t < -1e-8 || t > 1.00000001) continue;
            double w = Geom::dot(a + t*edge, normal) / scale;
            Hit hit{std::abs(w), std::abs(denom) / Geom::L2(edge), denom > 0 ? 1 : -1};
            if (w <= 0) negative.push_back(hit);
            if (w >= 0) positive.push_back(hit);
        }
    }
    double best = std::numeric_limits<double>::infinity();
    std::pair<double,double> result{best, best};
    if (negative.size() > 64 || positive.size() > 64) return {-1, -1};
    if (bevel) {
        // PowerStroke can double back inside a join. Its hidden diagonal
        // and the overlapping side are not boundaries of the painted face.
        // Walk inward from infinity, retaining only silhouette crossings.
        auto exposed = [](std::vector<Hit> &hits) {
            std::sort(hits.begin(), hits.end(), [](auto a, auto b) { return a.width > b.width; });
            int winding = 0;
            auto out = hits.begin();
            for (auto hit : hits) {
                if (!winding || winding + hit.sign == 0) *out++ = hit;
                winding += hit.sign;
            }
            hits.erase(out, hits.end());
        };
        exposed(negative);
        exposed(positive);
    }
    if (ambiguous) *ambiguous = negative.size() > 1 || positive.size() > 1;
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
    // An asymmetric offset for rounded caps and trimmed inside joins.
    Point tip{0, 0};
    bool recovered = false;

    // At a bevel, normal includes a tangential shear. Its projection
    // across the segment is one, keeping the supplied width unchanged.
    bool bevel = false;
    bool shifted = false;
    std::array<double, 3> positions{-.5, 0, .5};

    double layout(double v) const {
        if (!shifted || std::abs(v) >= 1) return v;
        double x = (v+1)*2;
        int i = int(x);
        return std::lerp(i ? positions[i-1] : -1., i == 3 ? 1. : positions[i], x-i);
    }

    Point at(double v) const {
        v = layout(v);
        if (recovered && std::abs(v) > 1) v *= 1.10;
        return center + (v * normal + std::abs(v) * tip) * (v < 0 ? neg : pos);
    }
};

using Strip = std::vector<Section>;
using Caps = std::array<int, 2>;
constexpr double bleed = 1.02;

} // namespace

// Only a mounted editor retains this cache. Sampling a PowerStroke normally
// intersects every section with the entire outline. A stop drag moves only
// one section. Include the previous width in the key for self-crossings.
struct PowerGradientGeometry {
    Outline outline;
    Strip samples;
    SPShape const *owner = nullptr;
    std::map<std::array<double, 5>, std::pair<double, double>> hits;

    std::pair<double, double> lookup(Point p, Point n, double previous) {
        auto [it, inserted] = hits.try_emplace({p.x(), p.y(), n.x(), n.y(), previous});
        if (inserted) it->second = widths(outline, p, n, previous);
        return it->second;
    }
};

std::shared_ptr<PowerGradientGeometry> LPEPowerGradient::beginEditing()
{
    if (auto cache = geometry.lock()) return cache;
    auto cache = std::make_shared<PowerGradientGeometry>();
    geometry = cache;
    return cache;
}

namespace {

// On the inside of a tight turn the offset can run backwards, even
// across several chords of a curve. Trim that fold at the intersection
// of the two advancing edges. The outside of the corner stays intact.
void trimJoins(Strip &strip, bool closed, double radius)
{
    auto count = strip.size() - closed;
    if (count < 4) return;
    for (double side : {-bleed, bleed}) {
        auto at = [&](size_t i) -> Section & { return strip[i % count]; };
        auto edge = [&](size_t i) { return at(i).at(side); };
        auto advance = [&](size_t i) {
            return Geom::dot(edge(i+1)-edge(i), at(i+1).center-at(i).center);
        };
        // Work in the middle copy so a fold can straddle the closed seam.
        // Bound the search even for paths full of tight reversals.
        auto budget = 4*count;
        for (size_t k = count; k+1 < count + strip.size() && budget; ++k) {
            if (!at(k).bevel && !at(k+1).bevel) continue;
            // A clipped join advances around a stationary center. Test
            // its inner edge against the incoming face instead.
            if (at(k).center == at(k+1).center) {
                auto incoming = at(k).center-at(k-1).center;
                if (Geom::dot(edge(k+1)-edge(k), incoming) >= 0) continue;
            } else if (advance(k) >= -1e-10) continue;
            auto origin = (at(k).center + at(k+1).center)/2;
            size_t a = k, b = k+1;
            while (budget && b-a+2 < count && (closed || (a > count && b+1 < 2*count))) {
                --budget;
                if (advance(a-1) <= 1e-12) { --a; continue; }
                if (advance(b) <= 1e-12) { ++b; continue; }
                auto p = edge(a), q = edge(b);
                auto l = edge(a-1)-p, r = edge(b+1)-q;
                auto det = Geom::cross(l, r);
                if (std::abs(det) < 1e-12) break;
                double t = Geom::cross(q-p, r)/det, u = Geom::cross(q-p, l)/det;
                if (t > 1 || u > 1) {
                    // Advance the nearer end first so a long straight
                    // edge can meet a run of short curve chords.
                    if (t > 1 && (u <= 1 || Geom::L2(edge(a-1)-origin) < Geom::L2(edge(b+1)-origin))) --a;
                    else ++b;
                    continue;
                }
                // A miter can stop just short of the other curved edge.
                if (t*Geom::L2(l) < -radius || u*Geom::L2(r) < -radius) break;
                auto join = p + t*l;
                // Move just this side. Section::at adds tip to both
                // edges, whereas the normal has opposite signs.
                for (size_t j = a; j <= b; ++j) {
                    auto &s = at(j);
                    auto delta = (join - s.at(side)) / (2*side*radius);
                    s.normal += delta;
                    s.tip += side < 0 ? -delta : delta;
                    s.bevel = true;
                }
                k = b-1;
                break;
            }
        }
    }
    if (closed && strip.front().tip != Point(0, 0)) {
        strip.back().normal = strip.front().normal;
        strip.back().tip = strip.front().tip;
        strip.back().bevel = true;
    }
}

Strip sections(Line spine, bool closed, Outline const &outline, double radius, double miter_limit,
               Caps caps, std::array<bool, 2> tapered, std::set<double> stations, unsigned mode, PowerGradientGeometry *cache)
{
    // A redundant node on a straight face must not truncate the join.
    // Compact only the sampling copy, leaving the editable nodes intact.
    size_t used = 1;
    for (size_t i = 1; i < spine.size(); ++i) {
        if (used > 1) {
            auto a = spine[used-1] - spine[used-2], b = spine[i] - spine[used-1];
            if (Geom::dot(a, b) > 0 && std::abs(Geom::cross(a, b)) <= 1e-12 * Geom::dot(a, b)) --used;
        }
        spine[used++] = spine[i];
    }
    spine.resize(used);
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
    constexpr double corner = 1.001; // distinguish joins from flattened smooth curves
    std::vector<double> miters;
    stations.insert({0, 1});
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

    // Throwing away the miter immediately after the corner folds the
    // inner rail back over itself whenever a stop lies inside its setback.
    // Relax the shear over twice the setback so both rails advance, even
    // with overscan. Short faces interpolate directly between their joins.
    std::vector<double> reach(spine.size());
    std::vector<double> shear_scale(spine.size(), 1);
    for (size_t i = 0; i < spine.size(); ++i) {
        if (miters[i] >= corner) {
            auto half = radius;
            if (!outline.empty()) {
                // The outer PowerStroke join may be round or clipped.
                // Use the longer hit on the bisector for the setback.
                auto [l, r] = widths(outline, spine[i], normals[i] * miters[i], -1);
                if (l < 0 || !std::isfinite(l+r)) return {};
                half = std::max(l, r);
            }
            // Cap an acute exterior miter with a line tangent to the
            // round join. The setback becomes tan(turn/4) instead of
            // tan(turn/2). Both faces still project to a full radius.
            if (outline.empty() && miters[i] > std::max(2., miter_limit)) {
                shear_scale[i] = 1 / (1 + miters[i]);
            }
            reach[i] = 2 * half * std::sqrt(miters[i]*miters[i] - 1) * shear_scale[i];
        }
        if (!i || reach[i-1] + reach[i] >= distance[i] - distance[i-1]) continue;
        if (reach[i-1]) stations.insert((distance[i-1] + reach[i-1]) / length);
        if (reach[i]) stations.insert((distance[i] - reach[i]) / length);
    }

    // Straight segments of PowerStroke can still change width.
    if (!outline.empty()) {
        for (int i = 1; i < 192; ++i) stations.insert(i / 192.);
        if (cache && (cache->outline != outline || cache->hits.size() > 2*stations.size()+256)) {
            cache->hits.clear();
            cache->outline = outline;
        }
    }
    Strip result;
    for (auto u : stations) {
        double s = u * length;
        auto end = std::lower_bound(distance.begin()+1, distance.end(), s);
        size_t i = std::min<size_t>(end - distance.begin(), distance.size()-1);
        double t = (s-distance[i-1]) / (distance[i]-distance[i-1]);
        auto p = (1-t)*spine[i-1] + t*spine[i];
        auto tangent = tangents[i-1];
        auto perpendicular = Point(-tangent.y(), tangent.x());
        bool first = t < 1e-9, last = t > 1-1e-9;
        bool bevel = reach[i-1] || reach[i];
        Point n;
        double left = radius;
        if (bevel) {
            auto span = distance[i] - distance[i-1];
            bool short_face = reach[i-1] + reach[i] >= span;
            auto shear = [&](size_t k, double fraction) {
                if (!reach[k]) return 0.;
                double weight = short_face ? 1-fraction : std::max(0., 1-fraction*span/reach[k]);
                return weight * shear_scale[k] * miters[k] * Geom::dot(normals[k], tangent);
            };
            n = perpendicular + tangent * (shear(i-1, t) + shear(i, 1-t));
        } else {
            auto n0 = first || miters[i-1] < corner ? normals[i-1] : perpendicular;
            auto n1 = last || miters[i] < corner ? normals[i] : perpendicular;
            n = Geom::unit_vector((1-t)*n0 + t*n1);
            if (first || last) left *= miters[first ? i-1 : i];
        }
        double right = left;
        bool recovered = false;
        if (!outline.empty()) {
            // Approach endpoints from inside so a butt cap isn't mistaken for a side.
            auto delta = u == 0 ? tangents.front() : u == 1 ? -tangents.back() : Point(0,0);
            double previous = result.empty() ? -1 : (result.back().neg + result.back().pos)/2;
            auto probe = closed ? p : p + delta * (length*1e-7);
            std::tie(left, right) = cache ? cache->lookup(probe, n, previous) : widths(outline, probe, n, previous);
            if (left < 0 || right < 0) return {}; // never recover a complexity rejection
            if (!std::isfinite(left + right)) {
                // The cached outline and the spine are rounded independently on save.
                // At a collapsed cap the tiny inward probe can miss either side.
                // Recover only a declared zero-width endpoint with a nearby vertex.
                if (closed || (u != 0 && u != 1) || !tapered[u == 1]) return {};
                auto const &boundary = outline.front();
                auto near = [&](Point q) { return Geom::L2(q-p) <= length*1e-5; };
                if (std::none_of(boundary.begin(), boundary.end(), near)) {
                    // Relative d serialization can lose a small displacement
                    // on an earlier cubic, translating the remaining outline.
                    // Extend the radius by one tolerance only at a unique
                    // apex. Ignore the repeated vertex closing the contour.
                    auto end = boundary.end()-1;
                    auto nearby = [&](Point q) { return Geom::L2(q-p) <= length*2e-5; };
                    auto tip = std::find_if(boundary.begin(), end, nearby);
                    if (tip == end || std::find_if(tip+1, end, nearby) != end) return {};
                    auto a = (tip == boundary.begin() ? *(end-1) : *(tip-1)) - *tip;
                    auto b = *(tip+1) - *tip;
                    if (Geom::dot(a, delta) <= 0 || Geom::dot(b, delta) <= 0 ||
                        Geom::dot(a, n) * Geom::dot(b, n) >= 0) return {};
                    // Verify both sides from the displaced tip. Never accept
                    // competing crossings or bypass the hit budget.
                    bool ambiguous = false;
                    auto [l, r] = widths(outline, *tip + delta*(length*1e-7), n, previous, &ambiguous);
                    if (ambiguous || l <= 0 || r <= 0 || !std::isfinite(l+r)) return {};
                }
                left = right = 0;
                recovered = true;
            }
        }
        // Insert the incoming and outgoing sides of the clipped corner
        // at the same station. trimJoins joins the inside edges.
        auto vertex = first ? i-1 : i;
        if (vertex < tangents.size() && shear_scale[vertex] < 1 && u == distance[vertex]/length) {
            auto face = [&](Point axis) {
                auto shift = shear_scale[vertex] * miters[vertex] * Geom::dot(normals[vertex], axis);
                return Point(-axis.y(), axis.x()) + axis * shift;
            };
            p = spine[vertex];
            result.push_back({u, p, face(vertex ? tangents[vertex-1] : tangents.back()), left, right});
            result.back().bevel = true;
            n = face(tangents[vertex]);
        }
        result.push_back({u, p, n, left, right});
        result.back().bevel = bevel && Geom::L2(n - perpendicular) > 1e-9;
        result.back().recovered = recovered && mode == LPEPowerGradient::PARALLEL;
    }

    // PowerStroke sections already use the measured outline on both sides.
    if (outline.empty() && radius > 0) trimJoins(result, closed, radius);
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
    // At a reconstructed tip, a percentage bleed also collapses. Provide
    // extra clipped coverage for the final taper so subpixel edge pixels
    // do not depend on which longitudinal color knots Cairo tessellates.
    if (result.front().recovered || result.back().recovered) {
        for (auto &section : result) section.recovered = true;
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

// Round the slope changes at longitudinal stops without moving a stop,
// overshooting its neighbors or smoothing across a coincident pair. Store
// the approximation only in the drawing snapshot shared by both exporters.
Ramp smoothRamp(Ramp const &input)
{
    Ramp result{input.front()};
    for (size_t i = 1; i < input.size(); ++i) {
        auto const &a = input[i-1], &b = input[i];
        double span = b.offset - a.offset;
        if (span <= 0) {
            result.push_back(b);
            continue;
        }
        Color m, n;
        for (size_t k = 0; k < 4; ++k) {
            // Harmonic mean of adjacent secants, in local span units.
            double delta = b.rgba[k] - a.rgba[k];
            auto slope = [&](Stop const &p, Stop const &q) {
                if (p.offset == q.offset) return delta;
                auto d = (q.rgba[k] - p.rgba[k]) * span / (q.offset - p.offset);
                return d * delta > 0 ? 2*d*delta / (d+delta) : 0.;
            };
            m[k] = i > 1 ? slope(input[i-2], a) : delta;
            n[k] = i+1 < input.size() ? slope(b, input[i+1]) : delta;
        }
        // For cubic Hermite interpolation the chord error is bounded by
        // max |second derivative| / 8. Skip subdivision of linear intervals.
        auto split = [&](auto &&self, Stop const &x, Stop const &y, Color const &dx,
                         Color const &dy, unsigned depth) -> void {
            double error = 0;
            Color midpoint, tangent, left, right;
            for (size_t k = 0; k < 4; ++k) {
                auto d = y.rgba[k] - x.rgba[k];
                error = std::max({error, std::abs(6*d - 4*dx[k] - 2*dy[k]),
                                         std::abs(6*d - 2*dx[k] - 4*dy[k])});
                midpoint[k] = (x.rgba[k] + y.rgba[k])/2 + (dx[k] - dy[k])/8;
                tangent[k] = .75*d - (dx[k] + dy[k])/8;
                left[k] = dx[k]/2;
                right[k] = dy[k]/2;
            }
            if (error <= 8./255 || depth == 6) {
                result.push_back(y);
                return;
            }
            Stop mid{(x.offset + y.offset)/2, midpoint};
            self(self, x, mid, left, tangent, depth+1);
            self(self, mid, y, tangent, right, depth+1);
        };
        split(split, a, b, m, n, 0);
    }
    return result;
}

// This snapshot belongs to a drawing, never to the SVG document. No references
// to live objects cross the boundary to the rendering thread.
class Ribbon final : public DrawingPaintServer {
public:
    // A move-to starts a new distance domain. Keep section runs disjoint
    // even when endpoints coincide, and share the ramps and paint server.
    struct Part {
        Strip strip;
        size_t first, count; // subpaths in the final d (two for a closed PowerStroke)
        bool closed;
    };
    std::vector<Part> parts;
    static constexpr size_t batch_samples = 256000;
    Ramp ramp, center, right, inner_left, inner_right;
    bool extended() const { return !inner_left.empty() || !inner_right.empty(); }
    std::set<double> stations, authored;
    std::vector<double> rows;
    unsigned mode;
    bool smooth = false;
    bool high_quality = false;
    std::array<StripCurve, 2> profiles;
    bool reversed = false;

    void position(Section &section, Part const &part) const {
        auto const &profile = profiles[part.closed];
        if (profile.keys.empty()) return;
        auto k = profile.at(reversed ? 1-section.u : section.u);
        double c = 2*k[2]-1;
        section.positions = {inner_left.empty() ? (c-1)/2 : 2*k[1]-1, c,
                             inner_right.empty() ? (c+1)/2 : 2*k[3]-1};
        section.shifted = true;
    }

    // Forward the native preference on backends supporting mesh dithering.
    // Cairo 1.18.6 currently produces identical mesh pixels either way.
    bool ditherable() const override { return true; }

    double coordinate(double u, double v) const {
        if (mode == ALONG || mode == PARALLEL) return u;
        return mode == MIRRORED ? std::abs(v) : (1+v)/2;
    }

    Ramp const &lane(double v) const {
        // SVG user coordinates are y-down. Negative normal is the left
        // edge looking along the path. v=0 is the spine, even off-center.
        if (mode != PARALLEL || v < 0) return ramp;
        if (v == 0 && !center.empty()) return center;
        return right;
    }

    Color colorAt(double u, double v, bool lower) const {
        if (extended() && std::abs(v) < 1) {
            auto const &inner = v < 0 ? inner_left : inner_right;
            auto const &edge = v < 0 ? ramp : right;
            double x = std::abs(v);
            bool outer = !inner.empty() && x >= .5;
            auto a = sample(outer ? inner : center, u, lower);
            auto b = sample(inner.empty() || outer ? edge : inner, u, lower);
            double t = inner.empty() ? x : 2*x - outer;
            if (smooth) t = t*t*(3-2*t);
            for (size_t k = 0; k < 4; ++k) a[k] = std::lerp(a[k], b[k], t);
            return a;
        }
        auto c = sample(lane(v), u, lower);
        if (mode == PARALLEL && center.empty() && v == 0) {
            // A geometric midpoint in a two-edge gradient has no color stop.
            auto left = sample(ramp, u, lower);
            for (size_t k = 0; k < 4; ++k) c[k] = (left[k] + c[k])/2;
        }
        if (smooth && !center.empty() && v != 0 && std::abs(v) < 1) {
            // A quadratic shoulder meets a straight flank tangentially at
            // 30% of each half-width. Both sides leave the spine horizontally.
            auto middle = sample(center, u, lower);
            double t = std::abs(v);
            double weight = t < .3 ? t*t/.51 : (t-.15)/.85;
            for (size_t k = 0; k < 4; ++k) c[k] = std::lerp(middle[k], c[k], weight);
        }
        return c;
    }

    bool discontinuity(double u) const {
        for (auto r : {&ramp, &center, &right, &inner_left, &inner_right}) {
            if (!r->empty() && sample(*r, u, true) != sample(*r, u, false)) return true;
        }
        return false;
    }

    // A null sampling argument requests just the opaque coverage mesh.
    void appendMesh(cairo_pattern_t *, Part const &, double opacity, RibbonSampling *,
                    std::span<size_t const> indices) const;
    CairoPatternUniqPtr makeMesh(double opacity, RibbonSampling *sampling) const;
    cairo_pattern_t *batchedPattern(cairo_t *cr, double opacity, bool adaptive,
                                    std::span<size_t const> boundaries) const;
    cairo_pattern_t *create_pattern(cairo_t *, Geom::OptRect const &, double opacity) const override;
};

} // namespace

Util::EnumDataConverter<unsigned> const LPEPowerGradient::converter(modes, std::size(modes));

Util::EnumDataConverter<unsigned> const LPEPowerGradient::edges(edgeModes, std::size(edgeModes));

PowerGradientRef::PowerGradientRef(Effect *effect, char const *key)
    : Parameter("", "", key, nullptr, effect)
    , ref(effect->getLPEObj())
{
    widget_is_visible = false;
    changed = ref.changedSignal().connect([this](SPObject *, SPObject *next) {
        modified.disconnect();
        if (next) {
            modified = next->connectModified([this](SPObject *, unsigned) { invalidate(); });
        }
        invalidate();
    });
}

void PowerGradientRef::invalidate()
{
    for (auto item : param_effect->getCurrrentLPEItems()) {
        item->requestModified(SP_OBJECT_MODIFIED_FLAG | SP_OBJECT_STYLE_MODIFIED_FLAG);
    }
}

SPLinearGradient *PowerGradientRef::get() const
{
    return dynamic_cast<SPLinearGradient *>(ref.getObject());
}

bool PowerGradientRef::param_readSVGValue(char const *value)
{
    href = value ? value : "";
    if (href.empty() || href[0] != '#') {
        ref.detach();
        return href.empty();
    }
    return ref.try_attach(href.c_str());
}

bool LPEPowerGradient::high_quality = false;
sigc::signal<void> LPEPowerGradient::quality_changed;

LPEPowerGradient::LPEPowerGradient(LivePathEffectObject *object)
    : Effect(object)
    , mapping(_("Mapping"), _("Map stops by length or local width"), "mapping",
              converter, &wr, this, ALONG, false)
    , reverse(_("Reverse colors"), _("Swap the ends of the gradient"), "reverse", &wr, this)
    , use_center(_("Centerline"), "", "use_center", &wr, this)
    , smooth(_("Smooth shading"), _("Round color transitions and centerline highlights"), "smooth_shading", &wr, this)
    , edge_source(_("Edge colors"), "", "edge_source", edges, &wr, this, INDEPENDENT, false)
    , center(this, "powergradient-center")
    , right(this, "powergradient-right")
    , inner_left(this, "powergradient-inner-left")
    , inner_right(this, "powergradient-inner-right")
    , primary_ref(this, "powergradient-primary")
    , positions("", "", "strip_positions", &wr, this)
    , interpolation("", "", "position_interpolation", &wr, this)
    , splits("", "", "position_splits", &wr, this)
    , preset("", "", "powergradient-preset", &wr, this)
    , preset_name("", "", "preset_name", &wr, this)
{
    registerParameter(&mapping);
    // Retain the legacy mapping flag for older SVGs. New mirror buttons
    // reverse the stops of a single gradient, including opacity and hard edges.
    reverse.param_widget_is_visible(false);
    registerParameter(&reverse);
    registerParameter(&use_center);
    registerParameter(&smooth);
    registerParameter(&edge_source);
    registerParameter(&center);
    registerParameter(&right);
    registerParameter(&inner_left);
    registerParameter(&inner_right);
    registerParameter(&primary_ref);
    registerParameter(&positions);
    registerParameter(&interpolation);
    registerParameter(&splits);
    registerParameter(&preset);
    registerParameter(&preset_name);
    _provides_knotholder_entities = true;

    // Each effect owns its connection, including effects in inactive windows.
    // Replace cached paint snapshots without a document edit or undo record.
    quality_connection = quality_changed.connect([this] {
        if (!high_quality) {
            scale_idle.disconnect();
            scale_connections.clear();
        }
        for (auto item : getCurrrentLPEItems()) {
            for (auto const &view : item->views) {
                if (view.drawingitem->drawing().getCanvasItemDrawing()) {
                    view.drawingitem->setStyle(item->style, item->context_style);
                }
            }
        }
    });
}

void LPEPowerGradient::doOnRemove(SPLPEItem const *)
{
    // The editor unlinks the effect before rewriting inkscape:path-effect.
    sp_lpe_item->requestDisplayUpdate(SP_OBJECT_MODIFIED_FLAG | SP_OBJECT_STYLE_MODIFIED_FLAG);
}

LPEPowerGradient::Profile LPEPowerGradient::profile() const
{
    Profile result;
    std::istringstream stream(positions.get_value().raw());
    stream.imbue(std::locale::classic());
    Station k;
    while (result.size() < 32 && stream >> k[0] >> k[1] >> k[2] >> k[3]) {
        if (!(k[0] >= 0 && k[0] <= 1) || (!result.empty() && k[0]-result.back()[0] < StripCurve::step-1e-12)) continue;
        k[2] = std::clamp(k[2], .01, .99);
        k[1] = std::clamp(k[1], .005, k[2]-.005);
        k[3] = std::clamp(k[3], k[2]+.005, .995);
        result.push_back(k);
    }
    if (result.empty()) result.push_back({.5, .25, .5, .75});
    return result;
}

std::set<double> LPEPowerGradient::subdivisions() const
{
    std::istringstream stream(splits.get_value().raw());
    stream.imbue(std::locale::classic());
    std::set<double> marks;
    for (double u; stream >> u && marks.size() < 32;) marks.insert(u);
    return marks;
}

StripCurve LPEPowerGradient::positionCurve(bool closed) const
{
    return StripCurve(profile(), smoothPositions(), closed, subdivisions());
}

void LPEPowerGradient::setProfile(Profile const &keys, std::set<double> const &marks)
{
    std::ostringstream out;
    out.imbue(std::locale::classic());
    out << std::setprecision(std::numeric_limits<double>::max_digits10);
    for (auto k : keys) {
        k[1] = std::min(k[1], k[2]-.005);
        k[3] = std::max(k[3], k[2]+.005);
        if (out.tellp()) out << " ";
        out << k[0] << " " << k[1] << " " << k[2] << " " << k[3];
    }
    std::ostringstream hints;
    hints.imbue(std::locale::classic());
    hints << std::setprecision(std::numeric_limits<double>::max_digits10);
    for (auto u : marks) hints << (hints.tellp() ? " " : "") << u;
    if (hints.str() != splits.get_value().raw()) setting("position_splits", hints.str());
    setting("strip_positions", out.str());
}

// Canvas affine changes invalidate NRStyle. A monitor scale change only
// recreates the canvas stores in 1.4.4. Refresh our drawing snapshots too,
// without touching the document. SPItem::invoke_show registers the new view
// just *after* setStyle, so collect the canvases on the next main-loop turn.
void LPEPowerGradient::watchDisplayScale()
{
    if (scale_idle.connected() || !gdk_display_get_default()) return;
    scale_idle = Glib::signal_idle().connect([this] {
        scale_connections.clear();
        std::set<UI::Widget::Canvas *> canvases;
        for (auto item : getCurrrentLPEItems()) {
            for (auto const &view : item->views) {
                if (auto drawing = view.drawingitem->drawing().getCanvasItemDrawing()) {
                    canvases.insert(drawing->get_canvas());
                }
            }
        }
        for (auto canvas : canvases) {
            scale_connections.emplace_back(canvas->property_scale_factor().signal_changed().connect([this, canvas] {
                for (auto item : getCurrrentLPEItems()) {
                    for (auto const &view : item->views) {
                        auto drawing = view.drawingitem->drawing().getCanvasItemDrawing();
                        if (drawing && drawing->get_canvas() == canvas) {
                            view.drawingitem->setStyle(item->style, item->context_style);
                        }
                    }
                }
            }));
        }
        return false;
    });
}

void LPEPowerGradient::applyPaint(SPStyle const &style, NRStyleData &drawing)
{
    auto path = dynamic_cast<SPShape *>(style.object);
    if (!path || !path->hasPathEffectOfType(POWERGRADIENT)) return;

    auto stack = path->getPathEffects();
    std::erase_if(stack, [](Effect const *e) { return !e->isVisible(); });
    auto effect = dynamic_cast<LPEPowerGradient *>(path->getFirstPathEffectOfType(POWERGRADIENT));
    if (!effect) return;
    auto id = path->getId() ? path->getId() : "(unnamed)";
    if (!effect->isVisible()) {
        effect->failures.erase(id);
        return;
    }
    auto fail = [&](char const *why) {
        if (auto cache = effect->geometry.lock()) cache->owner = nullptr;
        auto &last = effect->failures[id];
        if (last == why) return;
        last = why;
        g_printerr("Power Gradient [%s] fallback: %s\n", id, why);
    };
    if (stack.empty() || stack.back() != effect) return fail(_("Move Power Gradient to the end of the effect stack."));
    if (!path->curve()) return fail(_("No curve. Check the source path and PowerStroke."));
    auto stroke = std::find_if(stack.begin(), stack.end(), [](Effect const *e) {
        return e->effectType() == POWERSTROKE;
    });
    bool variable = stroke != stack.end();
    if (variable && std::distance(stroke, stack.end()) != 2) return fail(_("Place PowerStroke immediately before Power Gradient."));

    // The normal drawing style has already resolved links and built the stop vector.
    auto gradient = dynamic_cast<SPLinearGradient const *>(
        variable ? style.getFillPaintServer() : style.getStrokePaintServer());
    if (!gradient || gradient->vector.stops.size() < 2 || gradient->vector.stops.size() > 256) return fail(_("Use a linear gradient with 2–256 stops on the stroke or PowerStroke fill."));
    if (!variable && (style.vector_effect.stroke || !(drawing.stroke_width > 0))) return fail(_("Use a positive, scaling stroke width."));

    auto const &output = path->curve()->get_pathvector();
    auto spine = &output;
    if (variable) {
        // A cached d can be displayed on load before the stack is evaluated.
        if (stroke == stack.begin() && path->curveBeforeLPE()) {
            spine = &path->curveBeforeLPE()->get_pathvector();
        } else {
            if ((*stroke)->getCurrentShape() != path || (*stroke)->pathvector_after_effect != *spine) return fail(_("PowerStroke input is unavailable. Recalculate the stack or simplify preceding effects."));
            spine = &(*stroke)->pathvector_before_effect;
        }
    }
    auto paint = std::make_unique<Ribbon>();
    // CLI exports can have a GDK display. Capture the actual application
    // mode here so rendering threads only read their immutable snapshot.
    paint->high_quality = high_quality || !Application::exists() || !INKSCAPE.use_gui();
    paint->mode = effect->mapping;
    auto preview = effect->preview.lock();
    if (preview && preview->owner != path) preview.reset();
    auto read = [&](SPLinearGradient const *source, Ramp &out, unsigned lane) {
        for (auto const &stop : source->vector.stops) {
            float rgb[3];
            stop.color.get_rgb_floatv(rgb);
            out.push_back({stop.offset, {rgb[0], rgb[1], rgb[2], stop.opacity}});
        }
        if (preview && preview->lane == lane) {
            auto i = preview->stop + preview->padded; // SVG vector can have an implicit stop at 0
            if (i < out.size()) out[i].offset = preview->offset;
        }
        if (effect->reverse) {
            std::reverse(out.begin(), out.end());
            for (auto &s : out) s.offset = 1 - s.offset;
        }
    };
    bool invalid = false;
    read(gradient, paint->ramp, 0);
    if (paint->mode == PARALLEL) {
        auto extra = [&](PowerGradientRef const &ref, Ramp &out, unsigned lane) {
            if (auto source = ref.get()) {
                source->ensureVector();
                if (source->vector.stops.size() >= 2 && source->vector.stops.size() <= 256) {
                    read(source, out, lane);
                    return;
                }
            }
            if (!ref.param_getSVGValue().empty()) invalid = true;
            out = paint->ramp;
        };
        auto source = effect->use_center ? effect->edge_source.get_value() : INDEPENDENT;
        if (source == LEFT) paint->right = paint->ramp;
        else extra(effect->right, paint->right, 2);
        if (source == RIGHT) paint->ramp = paint->right;
        if (effect->use_center) {
            extra(effect->center, paint->center, 1);
            if (!effect->inner_left.param_getSVGValue().empty()) extra(effect->inner_left, paint->inner_left, 3);
            if (!effect->inner_right.param_getSVGValue().empty()) extra(effect->inner_right, paint->inner_right, 4);
            bool dragging = preview && !preview->keys.empty();
            if (dragging || !effect->positions.get_value().empty()) {
                paint->reversed = effect->reverse;
                for (bool closed : {false, true}) {
                    if (std::none_of(spine->begin(), spine->end(), [=](auto &p){ return p.closed() == closed; })) continue;
                    auto &profile = paint->profiles[closed];
                    profile = dragging ? StripCurve(preview->keys, effect->smoothPositions(), closed)
                                       : effect->positionCurve(closed);
                    if (profile.keys.size() > 1) {
                        for (auto const &k : profile.keys) {
                            double u = paint->reversed ? 1-k[0] : k[0];
                            paint->stations.insert(u);
                            paint->authored.insert(u);
                        }
                    }
                }
            }
        }
        paint->smooth = effect->smooth;
        if (paint->smooth) {
            for (auto lane : {&paint->ramp, &paint->center, &paint->right, &paint->inner_left, &paint->inner_right}) {
                for (auto const &stop : *lane) paint->authored.insert(stop.offset);
                if (!lane->empty()) *lane = smoothRamp(*lane);
            }
        }
    }
    if (paint->mode == ALONG || paint->mode == PARALLEL) {
        for (auto lane : {&paint->ramp, &paint->center, &paint->right, &paint->inner_left, &paint->inner_right}) {
            for (auto const &s : *lane) paint->stations.insert(s.offset);
        }
    }

    // Overscan is clipped by the actual stroke/outline. Hold the end colors
    // outside the nominal edges to avoid a transparent antialiasing seam.
    std::set<double> rows{-bleed, bleed};
    if (paint->mode == PARALLEL) {
        rows.insert({-1., 1.});
        if (!paint->center.empty()) {
            rows.insert(0.);
            if (paint->extended()) {
                if (!paint->inner_left.empty()) rows.insert(-.5);
                if (!paint->inner_right.empty()) rows.insert(.5);
                if (paint->smooth) for (int i = -7; i <= 7; ++i) rows.insert(i/8.);
            } else if (paint->smooth) rows.insert({-.3, -.175, -.05, .05, .175, .3});
        }
    }
    for (auto const &s : paint->ramp) {
        if (paint->mode == MIRRORED) rows.insert({-s.offset, s.offset});
        if (paint->mode == ACROSS) rows.insert(2*s.offset - 1);
    }
    Caps caps{style.stroke_linecap.computed, style.stroke_linecap.computed};
    std::array<bool, 2> tapered{};
    if (variable) {
        auto cap = [&](char const *key) {
            auto value = (*stroke)->getRepr()->attribute(key);
            if (!g_strcmp0(value, "round")) return SP_STROKE_LINECAP_ROUND;
            if (!g_strcmp0(value, "square") || !g_strcmp0(value, "peak")) return SP_STROKE_LINECAP_SQUARE;
            return SP_STROKE_LINECAP_BUTT;
        };
        caps = {cap("start_linecap_type"), cap("end_linecap_type")};
        auto repr = (*stroke)->getRepr();
        tapered = {!g_strcmp0(repr->attribute("start_linecap_type"), "zerowidth"),
                   !g_strcmp0(repr->attribute("end_linecap_type"), "zerowidth")};
    }
    auto cache = effect->geometry.lock();
    // PowerStroke 1.3+ emits boundaries in input order, one per open
    // spine and two per closed spine. Never intersect a neighboring stroke.
    size_t next = 0, sections_total = 0, largest = 0;
    double limit = style.stroke_linejoin.computed == SP_STROKE_LINEJOIN_MITER ? drawing.miter_limit : 1;
    for (auto const &component : *spine) {
        if (component.empty()) {
            if (!variable) ++next;
            continue;
        }
        bool closed = component.closed();
        size_t count = variable && closed ? 2 : 1;
        Outline outline;
        if (variable) {
            if (next + count > output.size()) return fail(_("Check the PowerStroke outline and closed seam."));
            for (size_t i = next; i < next + count; ++i) {
                auto line = polyline(output[i]);
                if (line.size() < 3) return fail(_("PowerStroke boundary collapsed. Check caps and width."));
                if (line.front() != line.back()) line.push_back(line.front());
                outline.push_back(std::move(line));
            }
        }
        auto points = polyline(component);
        if (points.size() < 2) return fail(_("Degenerate or complex spine. Check nodes or simplify."));
        auto const &profile = paint->profiles[closed];
        auto probes = paint->stations;
        profile.probes(probes, paint->reversed);
        if (profile.keys.size() > 1 && !variable) {
            for (int i = 1; i < 64; ++i) probes.insert(i/64.);
        }
        auto strip = sections(std::move(points), closed, outline, drawing.stroke_width/2, limit, caps, tapered,
                              std::move(probes), paint->mode, paint->parts.empty() ? cache.get() : nullptr);
        if (strip.empty()) return fail(variable
            ? _("Cannot match PowerStroke edges. Check sharp turns, caps and width handles.")
            : _("Cannot follow spine. Check for zero length or a tight reversal."));
        // A section can bend at the spine when a sharp join is trimmed.
        // Include that bend even in mappings without a center color stop.
        if (!rows.count(0.) && std::any_of(strip.begin(), strip.end(), [](auto const &s) {
                return s.bevel && s.tip != Point(0, 0);
            })) rows.insert(0.);
        largest = std::max(largest, strip.size());
        if (largest*rows.size() > 32000)
            return fail(_("Over 32,000 samples. Reduce stops or strips, simplify the path or turn off smoothing."));
        sections_total += strip.size();
        // Bound retained geometry separately from transient mesh storage.
        if (sections_total > (128u << 20) / sizeof(Section))
            return fail(_("Too much outline geometry. Split the text or compound path."));
        auto &part = paint->parts.emplace_back(std::move(strip), next, count, closed);
        for (auto &section : part.strip) paint->position(section, part);
        next += count;
    }
    paint->rows.assign(rows.begin(), rows.end());
    if (paint->parts.empty()) return fail(_("No drawable subpaths."));
    if (next != output.size()) return fail(_("Check the PowerStroke outline and closed seam."));
    if (cache && !paint->center.empty()) {
        cache->samples = paint->parts.front().strip;
        cache->owner = path;
    }
    if (invalid) fail(_("Using the primary ramp for a missing strip. Restore its gradient with 2–256 stops."));
    else effect->failures.erase(id);
    // A batched Fast paint also caches a device-resolution surface.
    if (high_quality || sections_total * rows.size() > Ribbon::batch_samples) effect->watchDisplayScale();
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

void appendStop(XML::Node *vector, double u, Color const &c)
{
    auto stop = child(vector, "svg:stop");
    stop->setAttributeSvgDouble("offset", u);
    stop->setAttribute("stop-color", rgb(c));
    if (c[3] < 1) stop->setAttributeSvgDouble("stop-opacity", c[3]);
}

void writeStops(XML::Node *vector, Ribbon const &paint)
{
    if (paint.mode == MIRRORED) {
        for (auto it = paint.ramp.rbegin(); it != paint.ramp.rend(); ++it) {
            if (it->offset > 0) appendStop(vector, (1-it->offset)/2, it->rgba);
        }
    }
    for (auto const &s : paint.ramp) {
        appendStop(vector, paint.mode == MIRRORED ? (1+s.offset)/2 : s.offset, s.rgba);
    }
}

// Portable SVG has no two-dimensional paint. Approximate longitudinal
// changes with transverse gradients, also on a perfectly straight path.
Strip portableSections(Ribbon const &paint, Ribbon::Part const &part)
{
    Strip result{part.strip.front()};
    for (size_t i = 1; i < part.strip.size(); ++i) {
        auto const &a = part.strip[i-1], &b = part.strip[i];
        double change = 0;
        if (a.u != b.u) {
            for (auto lane : {&paint.ramp, &paint.center, &paint.right, &paint.inner_left, &paint.inner_right}) {
                if (lane->empty()) continue;
                auto x = sample(*lane, a.u, false), y = sample(*lane, b.u, true);
                for (size_t k = 0; k < 4; ++k) change = std::max(change, std::abs(x[k]-y[k]));
            }
        }
        if (paint.profiles[part.closed].smooth) for (int k = 0; k < 3; ++k) {
            change = std::max(change, 2*std::abs(a.positions[k]-b.positions[k]));
        }
        int steps = std::ceil(std::min({64. * change, 64., Geom::L2(b.center-a.center)}));
        for (int j = 1; j < steps && result.size() < 8192; ++j) {
            double f = double(j)/steps;
            result.push_back({std::lerp(a.u, b.u, f), (1-f)*a.center + f*b.center,
                              (1-f)*a.normal + f*b.normal, std::lerp(a.neg, b.neg, f),
                              std::lerp(a.pos, b.pos, f)});
            result.back().tip = (1-f)*a.tip + f*b.tip;
            result.back().bevel = a.bevel || b.bevel;
            result.back().shifted = a.shifted;
            if (paint.profiles[part.closed].smooth) paint.position(result.back(), part);
            else if (a.shifted) for (int k = 0; k < 3; ++k) {
                result.back().positions[k] = std::lerp(a.positions[k], b.positions[k], f);
            }
        }
        result.push_back(b);
    }
    return result;
}

void writeSlices(XML::Node *layer, XML::Node *defs, std::string const &prefix, Ribbon const &paint,
                 Ribbon::Part const &part)
{
    Strip dense;
    if (paint.mode == PARALLEL) {
        dense = portableSections(paint, part);
    } else {
        auto vector = child(defs, "svg:linearGradient");
        vector->setAttribute("id", prefix);
        writeStops(vector, paint);
    }
    // Overlapping strips compound alpha. Disable antialiasing on the
    // internal joins only. The clip still antialiases the silhouette.
    bool translucent = false;
    for (auto lane : {&paint.ramp, &paint.center, &paint.right, &paint.inner_left, &paint.inner_right}) {
        if (std::any_of(lane->begin(), lane->end(), [](auto const &s) { return s.rgba[3] < 1; })) {
            translucent = true;
            layer = child(layer, "svg:g");
            layer->setAttribute("shape-rendering", "crispEdges");
            break;
        }
    }
    auto const &strip = dense.empty() ? part.strip : dense;
    for (size_t i = 1; i < strip.size(); ++i) {
        auto const &a = strip[i-1], &b = strip[i];
        auto start = a.at(-bleed), end = a.at(bleed);
        auto next = b.at(-bleed), far = b.at(bleed);
        // Split a mirrored round cap into two fans. Their common apex is
        // the center of the cap and their color runs radially outward.
        bool fan = paint.mode == MIRRORED && a.center == b.center && !a.bevel;
        // A trimmed section bends at the spine. Keep that vertex when
        // tessellating, and project each half onto its own gradient.
        bool split = !fan && (a.bevel || b.bevel) && (a.tip != Point(0,0) || b.tip != Point(0,0));
        for (int side = 0; side < (fan || split ? 2 : 1); ++side) {
            if (split) {
                start = a.center;
                next = b.center;
                end = a.at(side ? bleed : -bleed);
                far = b.at(side ? bleed : -bleed);
            }
            Point p, q;
            if (fan) {
                start = next = a.center;
                end = a.at(side ? bleed : -bleed);
                far = b.at(side ? bleed : -bleed);
                p = a.center;
                q = (a.at(side ? 1 : -1) + b.at(side ? 1 : -1))/2;
                p = 2*p - q; // center is the middle of the mirrored ramp
            } else if (paint.mode == ALONG && a.center == b.center) {
                p = a.center;
                q = (end+far)/2;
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
                if (split) {
                    auto center = (a.center+b.center)/2;
                    if (side) p = 2*center-q;
                    else q = 2*center-p;
                }
                if ((a.bevel || b.bevel) && a.center != b.center) {
                    // The tile edges skew through a turn, but the gradient
                    // still measures perpendicular distance from this face.
                    auto axis = Geom::unit_vector(b.center - a.center);
                    q -= axis * Geom::dot(q-p, axis);
                }
            }
            if (Geom::L2(q-p) < 1e-10) continue;
            auto id = prefix + "-" + std::to_string(2*i+side);
            auto gradient = child(defs, "svg:linearGradient");
            gradient->setAttribute("id", id);
            double alpha = 1;
            if (paint.mode == ALONG && a.center == b.center) {
                // Both sides of this join share a single longitudinal color.
                auto color = paint.colorAt(a.u, 0, false);
                alpha = color[3];
                appendStop(gradient, 0, color);
                appendStop(gradient, 1, color);
            } else if (paint.mode == PARALLEL) {
                double u = (a.u+b.u)/2;
                auto mid = (a.center+b.center)/2;
                auto offset = std::clamp(Geom::dot(mid-p, q-p)/Geom::dot(q-p, q-p), 0., 1.);
                Section middle{u};
                if (paint.profiles[part.closed].smooth) paint.position(middle, part);
                for (double v : paint.rows) {
                    if (std::abs(v) > 1) continue;
                    double x = paint.profiles[part.closed].smooth ? middle.layout(v) : (a.layout(v)+b.layout(v))/2;
                    double t = std::lerp(offset, x < 0 ? 0. : 1., std::abs(x));
                    auto color = paint.colorAt(u, v, false);
                    alpha = std::min(alpha, color[3]);
                    appendStop(gradient, t, color);
                }
            } else {
                gradient->setAttribute("xlink:href", "#" + prefix);
                if (translucent) {
                    for (auto const &stop : paint.ramp) alpha = std::min(alpha, stop.rgba[3]);
                }
            }
            gradient->setAttribute("gradientUnits", "userSpaceOnUse");
            gradient->setAttributeSvgDouble("x1", p.x());
            gradient->setAttributeSvgDouble("y1", p.y());
            gradient->setAttributeSvgDouble("x2", q.x());
            gradient->setAttributeSvgDouble("y2", q.y());

            // Some renderers override crispEdges at export. Keep subpixel
            // coverage for nearly opaque tiles, tapering it to zero where
            // the paint fades out. Fully opaque strokes tolerate more bleed.
            auto bleedAlong = translucent ? 0.3 * alpha * alpha : 1.5;
            if (split) {
                bleedAlong = std::min(bleedAlong, .015*a.neg);
            }
            auto extend = [bleedAlong](Point x, Point y) {
                auto v = x-y;
                return x + v * std::min(0.5, bleedAlong/std::max(1e-9, Geom::L2(v)));
            };
            auto vertex = [&](Point x, Point y) {
                Point v = extend(x, y);
                return sp_svg_number_write_de(v.x(), 8, -8) + "," + sp_svg_number_write_de(v.y(), 8, -8);
            };
            auto slice = child(layer, "svg:path");
            slice->setAttribute("d", "M" + vertex(start, next) + " " + vertex(next, start) +
                                     " " + vertex(far, end) + " " + vertex(end, far) + "Z");
            slice->setAttribute("fill", "url(#" + id + ")");
            if (split && !translucent) {
                // The longitudinal overlap vanishes at a fan's apex.
                // Cover the shared antialiased edge with the same paint.
                slice->setAttribute("stroke", "url(#" + id + ")");
                slice->setAttributeSvgDouble("stroke-width", .02*a.neg);
                slice->setAttribute("stroke-linejoin", "round");
            }
        }
    }
}

// Interpolate a cubic through both ends and the one-third and two-thirds
// samples. Parameterize by path distance to preserve the color progression.
// Mirrored round caps have constant distance and uniform angular samples.
struct MeshSpan {
    Ribbon const &paint;
    Ribbon::Part const &part;
    size_t a, b;
    Strip const &strip = part.strip;

    double time(size_t i) const {
        double length = strip[b].u - strip[a].u;
        return length ? (strip[i].u - strip[a].u) / length : double(i-a) / (b-a);
    }

    Geom::CubicBezier curve(double v) const {
        auto point = [&](double t) {
            size_t i = a+1;
            while (i < b && time(i) < t) ++i;
            double f = (t - time(i-1)) / (time(i) - time(i-1));
            if (paint.profiles[part.closed].smooth) {
                // A stop can cut a cubic anywhere. Evaluate the actual row at
                // the fitting coordinate, even between two geometry probes.
                // For constant straight sections this recovers the exact cubic.
                auto l = strip[i-1], r = strip[i];
                l.u = r.u = std::lerp(l.u, r.u, f);
                paint.position(l, part);
                r.positions = l.positions;
                return (1-f)*l.at(v) + f*r.at(v);
            }
            return (1-f)*strip[i-1].at(v) + f*strip[i].at(v);
        };
        auto p = strip[a].at(v), q = strip[b].at(v);
        auto m = point(1./3), n = point(2./3);
        return Geom::CubicBezier(p, (18*m - 9*n - 5*p + 2*q)/6,
                                    (18*n - 9*m - 5*q + 2*p)/6, q);
    }

    bool fits(Output quality) const {
        if (b == a+1) return true;
        // Sections are piecewise linear across the width. Testing both
        // extremes and the center bounds the error for all intervening stops.
        for (double v : {-bleed, -.5, 0., .5, bleed}) {
            if (std::abs(v) == .5 && !strip[a].shifted) continue;
            auto side = curve(v);
            for (size_t i = a+1; i <= b; ++i) {
                // Stay inside the 2% overscan, even near a taper.
                double radius = std::min(strip[i].neg, strip[i].pos);
                double tol = quality == Output::Maximum ? std::min(.25, .006 * radius) :
                             quality == Output::Balanced ? std::min(.4, .01 * radius) :
                                                          std::min(.8, .016 * radius);
                auto p = strip[i].at(v);
                auto mid = (strip[i-1].at(v) + p)/2;
                if (Geom::L2(side.pointAt(time(i)) - p) > tol ||
                    Geom::L2(side.pointAt((time(i-1)+time(i))/2) - mid) > tol) return false;
            }
        }
        return true;
    }
};

// Only smooth shading inserts synthetic longitudinal samples. Within two
// authored boundaries each channel is piecewise linear, so its worst chord
// error occurs at a sample. Test all lanes, including alpha, on the correct
// sides of a hard stop. The same bound holds for their transverse blends.
size_t colorSplit(Ribbon const &paint, MeshSpan const &span, double limit)
{
    auto const &s = span.strip;
    auto first = s[span.a].u, last = s[span.b].u;
    size_t split = 0;
    if (first == last || !paint.smooth) return split;
    for (auto lane : {&paint.ramp, &paint.center, &paint.right, &paint.inner_left, &paint.inner_right}) {
        if (lane->empty()) continue;
        auto a = sample(*lane, first, false), b = sample(*lane, last, true);
        for (size_t i = span.a+1; i < span.b; ++i) {
            if (!paint.stations.count(s[i].u)) continue;
            auto c = sample(*lane, s[i].u, false);
            for (size_t k = 0; k < c.size(); ++k) {
                auto error = std::abs(c[k] - std::lerp(a[k], b[k], span.time(i)));
                if (error > limit) {
                    split = i;
                    limit = error;
                }
            }
        }
    }
    return split;
}

std::vector<size_t> meshSections(Ribbon const &paint, Ribbon::Part const &part, Output quality = Output::Maximum)
{
    auto const &s = part.strip;
    bool simplify = quality != Output::Maximum;
    auto const &stops = simplify && paint.smooth ? paint.authored : paint.stations;
    double limit = (quality == Output::Compact ? 12. : 5.) / 255;
    std::vector<size_t> result{0};
    // Never span a ramp stop or the junction between a cap and the path.
    auto subdivide = [&](auto &&self, size_t a, size_t b) -> void {
        MeshSpan span{paint, part, a, b};
        auto split = simplify ? colorSplit(paint, span, limit) : 0;
        if (!split && span.fits(quality)) {
            result.push_back(b);
        } else {
            size_t mid = split ? split : (a+b)/2;
            self(self, a, mid);
            self(self, mid, b);
        }
    };
    auto finish = [&](size_t end) {
        auto first = result.size()-1;
        subdivide(subdivide, result.back(), end);
        if (!simplify) return;
        // A geometry split can make an earlier color split redundant.
        // Recheck both tolerances before removing any internal boundary.
        auto out = first;
        for (size_t i = first+1; i < result.size(); ++i) {
            if (out > first) {
                MeshSpan joined{paint, part, result[out-1], result[i]};
                if (joined.fits(quality) && !colorSplit(paint, joined, limit)) --out;
            }
            result[++out] = result[i];
        }
        result.resize(out+1);
    };
    for (size_t i = 1; i+1 < s.size(); ++i) {
        bool before = s[i-1].u == s[i].u, after = s[i].u == s[i+1].u;
        // Keep each straight face and the limits of its shear separate.
        bool bevel = s[i-1].bevel || s[i].bevel || s[i+1].bevel;
        if (bevel || before != after || (!before && stops.count(s[i].u))) {
            finish(i);
        }
    }
    finish(s.size()-1);
    return result;
}

cairo_pattern_t *Ribbon::create_pattern(cairo_t *cr, Geom::OptRect const &, double opacity) const
{
    bool adaptive = high_quality;
    // Preserve the exact native side of a coincident stop. In particular,
    // mirrored jumps can fall halfway through a device pixel.
    for (auto lane : {&ramp, &center, &right, &inner_left, &inner_right}) {
        if (std::adjacent_find(lane->begin(), lane->end(), [](auto &a, auto &b) {
                return a.offset == b.offset && a.rgba != b.rgba;
            }) != lane->end()) {
            adaptive = false;
            break;
        }
    }

    // Partition the actual paint snapshot here. A late bevel can add a row
    // to all contours, and the unfolded editor keeps only the first part.
    size_t used = 0;
    std::vector<size_t> boundaries;
    for (size_t i = 0; i < parts.size(); ++i) {
        auto size = parts[i].strip.size() * rows.size();
        if (used + size > batch_samples) {
            if (boundaries.empty()) boundaries.push_back(0);
            boundaries.push_back(i);
            used = 0;
        }
        used += size;
    }
    if (!boundaries.empty()) {
        boundaries.push_back(parts.size());
        return batchedPattern(cr, opacity, adaptive, boundaries);
    }
    RibbonSampling sampling(adaptive ? cr : nullptr);
    auto mesh = makeMesh(opacity, &sampling);
    if (sampling.needed()) {
        try {
            auto mask = sampling.needs_mask ? makeMesh(1, nullptr) : nullptr;
            if (auto result = sampling.sample(mesh.get(), mask.get())) return result;
        } catch (std::bad_alloc const &) {
            // Keep the original mesh on allocation failure.
        }
    }
    return mesh.release();
}

cairo_pattern_t *Ribbon::batchedPattern(cairo_t *cr, double opacity, bool adaptive,
                                        std::span<size_t const> boundaries) const
{
    // The text layout has already shaped and positioned the outlines.
    // Use exactly the same contours here for linked text and ordinary paths.
    bool translucent = opacity < 1;
    for (auto lane : {&ramp, &center, &right, &inner_left, &inner_right}) {
        translucent |= std::any_of(lane->begin(), lane->end(), [](auto &stop) { return stop.rgba[3] < 1; });
    }
    // Reuse the exact fitted spans for the projection, color and coverage
    // passes, even when a batch intersects multiple supersampling windows.
    std::vector<std::vector<size_t>> fitted(parts.size());
    if (mode == PARALLEL) {
        for (size_t i = 0; i < parts.size(); ++i) fitted[i] = meshSections(*this, parts[i]);
    }
    auto supply = [&](size_t batch, auto draw) {
        RibbonSampling native(nullptr);
        CairoPatternUniqPtr mesh(cairo_pattern_create_mesh());
        CairoPatternUniqPtr mask(translucent ? cairo_pattern_create_mesh() : nullptr);
        for (size_t i = boundaries[batch]; i < boundaries[batch+1]; ++i) {
            appendMesh(mesh.get(), parts[i], opacity, &native, fitted[i]);
            if (mask) appendMesh(mask.get(), parts[i], 1, nullptr, fitted[i]);
        }
        return draw(mesh.get(), mask.get());
    };
    try {
        RibbonSampling plan(cr);
        plan.beginBatches(adaptive);
        // Project the fitted patch hulls without retaining a Cairo mesh.
        // One sampling grid keeps shared pixels consistent across batches.
        for (size_t n = 0; plan.enabled && n+1 < boundaries.size(); ++n) {
            for (size_t i = boundaries[n]; plan.enabled && i < boundaries[n+1]; ++i) {
                appendMesh(nullptr, parts[i], opacity, &plan, fitted[i]);
            }
            plan.finishBatch();
        }
        auto replay = [&] {
            for (size_t i = 0; i < parts.size(); ++i) {
                appendMesh(nullptr, parts[i], opacity, &plan, fitted[i]);
            }
        };
        if (auto result = plan.composite(supply, replay)) return result;
    } catch (std::bad_alloc const &) {
        // As for a single mesh, native drawing can avoid the pixel cache.
    }

    // Recording/vector targets and oversized images require a scalable
    // pattern. Record the same ordered draws, with no device-space bitmap.
    auto surface = cairo_recording_surface_create(CAIRO_CONTENT_COLOR_ALPHA, nullptr);
    auto recorder = cairo_create(surface);
    for (size_t n = 0; n+1 < boundaries.size(); ++n) {
        supply(n, [&](cairo_pattern_t *mesh, cairo_pattern_t *mask) {
            cairo_set_source(recorder, mesh);
            if (mask) {
                cairo_set_operator(recorder, CAIRO_OPERATOR_SOURCE);
                cairo_mask(recorder, mask);
            } else {
                cairo_paint(recorder);
            }
            return true;
        });
    }
    cairo_destroy(recorder);
    auto pattern = cairo_pattern_create_for_surface(surface);
    cairo_surface_destroy(surface);
    return pattern;
}

CairoPatternUniqPtr Ribbon::makeMesh(double opacity, RibbonSampling *sampling) const
{
    CairoPatternUniqPtr pattern(cairo_pattern_create_mesh());
    for (auto const &part : parts) {
        auto indices = mode == PARALLEL ? meshSections(*this, part) : std::vector<size_t>{};
        appendMesh(pattern.get(), part, opacity, sampling, indices);
    }
    return pattern;
}

void Ribbon::appendMesh(cairo_pattern_t *mesh, Part const &part, double opacity, RibbonSampling *sampling,
                        std::span<size_t const> indices) const
{
    auto const &strip = part.strip;
    // Use the same fitted boundaries as mesh export for parallel shading.
    // A long smooth bend typically needs only a handful of cubic spans.
    // Keep the original linear tessellation for older documents.
    bool colors = sampling && (mesh || sampling->projectColors());
    auto count = indices.empty() ? strip.size() : indices.size();
    for (size_t i = 1; i < count; ++i) {
        MeshSpan span{*this, part, indices.empty() ? i-1 : indices[i-1], indices.empty() ? i : indices[i]};
        auto const &a = strip[span.a], &b = strip[span.b];
        for (size_t j = 1; j < rows.size(); ++j) {
            double v = rows[j-1], w = rows[j];
            double mid = coordinate((a.u+b.u)/2, (v+w)/2);
            if (mesh) cairo_mesh_pattern_begin_patch(mesh);
            auto corner = [&](unsigned k, Section const &section, double row) {
                auto p = section.at(row);
                if (k == 0) {
                    if (mesh) cairo_mesh_pattern_move_to(mesh, p.x(), p.y());
                } else if ((k == 1 || k == 3) && span.b > span.a+1) {
                    auto side = span.curve(row);
                    auto c1 = side[k == 1 ? 1 : 2], c2 = side[k == 1 ? 2 : 1];
                    if (sampling && sampling->enabled) {
                        sampling->point(c1.x(), c1.y());
                        sampling->point(c2.x(), c2.y());
                    }
                    if (mesh) cairo_mesh_pattern_curve_to(mesh, c1.x(), c1.y(), c2.x(), c2.y(), p.x(), p.y());
                } else if (mesh) {
                    cairo_mesh_pattern_line_to(mesh, p.x(), p.y());
                }
                double u = coordinate(section.u, row);
                auto c = colors ? colorAt(u, row, mid < u) : Color{1, 1, 1, 1};
                c[3] *= opacity;
                if (sampling && sampling->enabled) sampling->point(p.x(), p.y(), k, c);
                if (mesh) cairo_mesh_pattern_set_corner_color_rgba(mesh, k, c[0], c[1], c[2], c[3]);
            };
            corner(0, a, v);
            corner(1, b, v);
            corner(2, b, w);
            corner(3, a, w);
            if (mesh) cairo_mesh_pattern_end_patch(mesh);
            if (sampling && sampling->enabled) sampling->finishPatch();
            if (!mesh && !sampling->enabled) return;
        }
    }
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
std::vector<MeshKnot> meshKnots(size_t size, Ribbon const &paint, Coordinate at)
{
    std::vector<MeshKnot> result;
    for (size_t i = 0; i < size; ++i) {
        double u = at(i);
        bool incoming = i && at(i-1) < u;
        bool outgoing = i+1 < size && at(i+1) < u;
        if (i && i+1 < size && incoming != outgoing &&
            paint.discontinuity(u)) {
            result.push_back({i, incoming});
        }
        result.push_back({i, i+1 < size ? outgoing : incoming});
    }
    return result;
}

// Keep the center and overscan. Compact lets the last color extend to the
// clipping margin. Balanced retains the exact edge colors at nominal width.
std::vector<double> meshWidth(Ribbon const &paint, Output quality)
{
    if (paint.extended() || quality == Output::Maximum || !paint.smooth || paint.center.empty()) return paint.rows;
    if (quality == Output::Compact) return {-bleed, -.21, 0., .21, bleed};
    return {-bleed, -1., -.2, 0., .2, 1., bleed};
}

void writeMesh(XML::Node *defs, std::string const &id, Ribbon const &paint, Ribbon::Part const &part, Output quality)
{
    auto const &strip = part.strip;
    auto const indices = meshSections(paint, part, quality);
    auto const width = meshWidth(paint, quality);
    // Inkscape paints row by row. Advancing one section per row keeps the
    // later pass above the earlier one across the full width of a crossing.
    auto rows = meshKnots(indices.size(), paint, [&](size_t i) {
        return paint.coordinate(strip[indices[i]].u, 0);
    });
    auto cols = meshKnots(width.size(), paint, [&](size_t j) {
        return paint.coordinate(0, width[j]);
    });
    auto mesh = child(defs, "svg:meshgradient");
    mesh->setAttribute("id", id);
    mesh->setAttribute("gradientUnits", "userSpaceOnUse");
    auto start = strip.front().at(width.front());
    mesh->setAttributeSvgDouble("x", start.x());
    mesh->setAttributeSvgDouble("y", start.y());
    for (size_t i = 0; i+1 < rows.size(); ++i) {
        MeshSpan span{paint, part, indices[rows[i].index], indices[rows[i+1].index]};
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
                bool longitudinal = paint.mode == ALONG || paint.mode == PARALLEL;
                auto color = paint.colorAt(u, width[wj], longitudinal ? rows[i+r].lower : lower_v);
                stop->setAttribute("stop-color", rgb(color));
                if (color[3] < 1) stop->setAttributeSvgDouble("stop-opacity", color[3]);
            };
            if (!i) corner(0, 0, 0, 1);
            corner(0, 1, 1, 1);
            corner(1, 1, 1, 0);
            if (!j) corner(1, 0, 0, 0);
        }
    }
}

std::string partPrefix(std::string const &prefix, Ribbon::Part const &part)
{
    return part.first ? prefix + "-part" + std::to_string(part.first) : prefix;
}

void writeMeshPath(XML::Node *group, XML::Node *defs, std::string const &prefix,
                   SPShape *path, Ribbon const &paint, bool variable, Output quality)
{
    auto const &curves = path->curve()->get_pathvector();
    auto css = sp_css_attr_from_style(path->style, SP_STYLE_FLAG_ALWAYS);
    for (auto const &part : paint.parts) {
        auto id = partPrefix(prefix, part) + "-mesh";
        writeMesh(defs, id, paint, part, quality);
        auto shape = child(group, "svg:path");
        auto first = curves.begin() + part.first;
        shape->setAttribute("d", sp_svg_write_path(Geom::PathVector(first, first + part.count)));
        for (auto key : {"fill", "fill-opacity", "fill-rule", "stroke", "stroke-opacity", "stroke-width",
                         "stroke-linecap", "stroke-linejoin", "stroke-miterlimit", "stroke-dasharray",
                         "stroke-dashoffset", "paint-order"}) {
            if (auto val = sp_repr_css_property(css, key, nullptr)) shape->setAttribute(key, val);
        }
        if (!variable && paint.parts.size() > 1) shape->setAttribute("fill", "none");
        shape->setAttribute(variable ? "fill" : "stroke", "url(#" + id + ")");
    }
    sp_repr_css_attr_unref(css);
}

void writeInterior(XML::Node *group, SPShape *path)
{
    // Fills obey the winding of the entire shape. Splitting them would
    // fill the counters in glyphs such as B, O and 8.
    auto interior = child(group, "svg:path");
    auto css = sp_css_attr_from_style(path->style, SP_STYLE_FLAG_ALWAYS);
    interior->setAttribute("d", sp_svg_write_path(path->curve()->get_pathvector()));
    for (auto key : {"fill", "fill-opacity", "fill-rule"}) {
        if (auto val = sp_repr_css_property(css, key, nullptr)) interior->setAttribute(key, val);
    }
    sp_repr_css_attr_unref(css);
}

void writePortable(XML::Node *group, XML::Node *defs, std::string const &prefix,
                   Ribbon const &paint, bool variable, NRStyleData const &drawing,
                   Geom::PathVector const &outline)
{
    auto clip = child(defs, "svg:clipPath");
    clip->setAttribute("id", prefix + "-clip");
    auto boundary = child(clip, "svg:path");
    boundary->setAttribute("d", sp_svg_write_path(outline));
    if (variable && drawing.fill_rule == CAIRO_FILL_RULE_EVEN_ODD) {
        boundary->setAttribute("clip-rule", "evenodd");
    }
    auto layer = child(group, "svg:g");
    layer->setAttribute("clip-path", "url(#" + prefix + "-clip)");
    layer->setAttributeSvgDouble("opacity", variable ? drawing.fill.opacity : drawing.stroke.opacity);
    for (auto const &part : paint.parts) {
        writeSlices(layer, defs, partPrefix(prefix, part), paint, part);
    }
}

} // namespace

double LPEPowerGradient::displayOffset(SPShape *path, unsigned lane, unsigned index, double authored) const
{
    auto pending = preview.lock();
    return pending && pending->owner == path && pending->lane == lane && pending->stop == index
           ? pending->offset : authored;
}

unsigned LPEPowerGradient::canvasSide() const
{
    if (mapping != PARALLEL) return 0;
    if (canvas_side == 3 && use_center && inner_left.get()) return 3;
    if (canvas_side == 4 && use_center && inner_right.get()) return 4;
    if (canvas_side == 1 && use_center && center.get()) return 1;
    if (canvas_side == 2 && (sourceLane(2) == 0 || right.get())) return 2;
    return 0;
}

unsigned LPEPowerGradient::sourceLane(unsigned side) const
{
    if ((side == 0 || side == 2) && mapping == PARALLEL && use_center) {
        if (edge_source == RIGHT && right.get()) return 2;
        if (edge_source == LEFT) return 0;
    }
    return side;
}

LPEPowerGradient::Guides LPEPowerGradient::canvasGuides(SPShape *path, bool fill)
{
    Guides guides;
    if (!isVisible() || !path->curve()) return guides;
    // Use the same sampled centerline, normal intersections, transforms and
    // crossing order as the live renderer. Skip its synthetic cap overscan.
    NRStyleData drawing(path->style);
    auto paint = dynamic_cast<Ribbon const *>((fill ? drawing.fill : drawing.stroke).server.get());
    if (!paint) return guides;
    auto const &strip = paint->parts.front().strip;
    auto first = strip.begin();
    auto last = strip.end() - 1;
    while (first < last && (first+1)->u == 0) ++first;
    while (last > first && (last-1)->u == 1) --last;
    if (first == last) return guides;
    auto affine = path->i2dt_affine();
    auto add = [&](double offset, Point p, unsigned side = 0) {
        guides[side].push_back({reverse ? 1-offset : offset, p * affine});
    };
    if (paint->mode == PARALLEL) {
        // Section::at maps logical rows through the local position profile.
        // Parameterize every lane by the spine, never by its own edge length.
        constexpr std::array rows{-1., 0., 1., -.5, .5};
        for (unsigned side : {0u, 3u, 1u, 4u, 2u}) {
            if (side == 1 && (!use_center || !center.get())) continue;
            if (side == 3 && paint->inner_left.empty()) continue;
            if (side == 4 && paint->inner_right.empty()) continue;
            if (sourceLane(side) == 2 && !right.get()) continue;
            guides[side].reserve(last - first + 1);
            for (auto s = first; s <= last; ++s) add(s->u, s->at(rows[side]), side);
        }
    } else if (paint->mode == ALONG) {
        for (auto s = first; s <= last; ++s) add(s->u, s->at(0));
    } else {
        // Show a transverse ruler halfway along the spine. Interpolate both
        // sides separately, falling back to a wider station at a pinch.
        auto hi = std::lower_bound(first+1, last+1, .5, [](Section const &s, double t){ return s.u < t; });
        auto lo = hi - 1;
        double t = (.5-lo->u)/(hi->u-lo->u);
        auto at = [&](double v) { return (1-t)*lo->at(v) + t*hi->at(v); };
        if (Geom::L2(at(1)-at(-1)) < 1e-7) {
            lo = hi = std::max_element(first, last+1, [](auto &a, auto &b){return a.pos+a.neg < b.pos+b.neg;});
        }
        if (paint->mode == ACROSS) {
            add(0, at(-1));
            add(.5, at(0));
            add(1, at(1));
        } else {
            add(0, at(0));
            add(1, at(-1));
        }
    }
    if (reverse) {
        for (auto &guide : guides) std::reverse(guide.begin(), guide.end());
    }
    return guides;
}

static bool buildGroup(XML::Node *group, SPShape *path, std::string const &prefix, Output output)
{
    if (!path->curve()) return false;
    NRStyleData drawing(path->style);
    auto paint = dynamic_cast<Ribbon *>(drawing.stroke.server.get());
    bool variable = !paint;
    if (variable) paint = dynamic_cast<Ribbon *>(drawing.fill.server.get());
    if (!paint) {
        g_warning("Power Gradient needs a supported path and a linear gradient to flatten.");
        return false;
    }

    Geom::PathVector fill, stroke;
    auto const &outline = variable ? fill : stroke;
    if (output == Output::Portable && (!item_find_paths(path, fill, stroke, true) || outline.empty())) {
        return false;
    }
    auto repr = path->getRepr();
    for (auto key : {"transform", "inkscape:label", "mask", "clip-path", "filter"}) {
        if (auto val = repr->attribute(key)) group->setAttribute(key, val);
    }
    group->setAttributeSvgDouble("opacity", SP_SCALE24_TO_FLOAT(path->style->opacity.value));
    group->setAttribute("stroke", "none");
    auto defs = child(group, "svg:defs");
    bool interior = !variable && !path->style->fill.isNone() &&
                    (output == Output::Portable || paint->parts.size() > 1);
    auto const &order = drawing.paint_order_layer;
    bool stroke_first = std::find(order.begin(), order.end(), NRStyleData::PAINT_ORDER_STROKE) <
                        std::find(order.begin(), order.end(), NRStyleData::PAINT_ORDER_FILL);
    if (interior && !stroke_first) writeInterior(group, path);
    if (output != Output::Portable) {
        writeMeshPath(group, defs, prefix, path, *paint, variable, output);
    } else {
        writePortable(group, defs, prefix, *paint, variable, drawing, outline);
    }
    if (interior && stroke_first) writeInterior(group, path);

    return true;
}

bool renderPowerGradient(XML::Node *group, SPShape *path, std::string const &prefix, bool mesh)
{
    return buildGroup(group, path, prefix, mesh ? Output::Balanced : Output::Portable);
}

SPLPEItem *LPEPowerGradient::flatten(SPLPEItem *item, Output output)
{
    auto path = dynamic_cast<SPShape *>(item);
    if (!path || !path->curve()) return item;
    auto doc = path->document;
    auto repr = path->getRepr();
    auto parent = repr->parent();
    auto id = path->getId() ? std::string(path->getId()) : doc->generate_unique_id("g");
    auto prefix = doc->generate_unique_id("powerGradient");
    auto group = doc->getReprDoc()->createElement("svg:g");
    if (!buildGroup(group, path, prefix, output)) {
        GC::release(group);
        return item;
    }

    // Finish building the replacement before changing the live item.
    parent->addChildAtPos(group, repr->position());
    auto result = dynamic_cast<SPLPEItem *>(doc->getObjectByRepr(group));
    GC::release(group);
    if (!result) {
        parent->removeChild(group);
        return item;
    }
    // Removing the stack can replace a parametric shape with an SPPath.
    if (auto replaced = path->removeAllPathEffects(true)) replaced->deleteObject(false);
    group->setAttribute("id", id);
    return result;
}

// The Node tool uses the same sampled sections as live paint. No helper
// paths, warning flags or canvas coordinates are written into the drawing.
static Ribbon *ribbon(NRStyleData &drawing)
{
    if (auto r = dynamic_cast<Ribbon *>(drawing.fill.server.get())) return r;
    return dynamic_cast<Ribbon *>(drawing.stroke.server.get());
}

bool LPEPowerGradient::drawUnfolded(SPShape *path, cairo_t *cr, double width, double height)
{
    // This style owns a fresh paint snapshot. Reuse all evaluated rows,
    // stops, section positions and the live mesh fitter. Only replace the
    // physical cross sections, including the collapsed tips, by a rectangle.
    NRStyleData drawing(path->style);
    auto paint = ribbon(drawing);
    if (!paint || paint->mode != PARALLEL) return false;
    // One set of handles edits every part. The unfolded view and canvas
    // rulers both use the first drawable spine as their reference.
    paint->parts.resize(1);
    auto &strip = paint->parts.front().strip;
    strip.erase(std::unique(strip.begin(), strip.end(), [](auto &a, auto &b){ return a.u == b.u; }), strip.end());
    if (strip.size() < 2) return false;
    for (auto &s : strip) {
        s.center = {width*s.u, height/2};
        s.normal = {0, 1};
        s.neg = s.pos = height/2;
        s.tip = {0, 0};
        s.recovered = false;
    }
    auto alpha = (paint == drawing.fill.server.get() ? drawing.fill : drawing.stroke).opacity;
    auto mesh = paint->create_pattern(cr, {}, alpha * SP_SCALE24_TO_FLOAT(path->style->opacity.value));
    cairo_set_source(cr, mesh);
    cairo_rectangle(cr, 0, 0, width, height);
    cairo_fill(cr);
    cairo_pattern_destroy(mesh);
    return true;
}

class StripHandle final : public LPEKnotHolderEntity {
    size_t key;
    unsigned lane;

    Point locate(Point const *move) const {
        auto pg = static_cast<LPEPowerGradient *>(_effect);
        auto pending = pg->preview.lock();
        auto profile = pending && pending->owner == item && !pending->keys.empty() ? pending->keys : pg->profile();
        if (key >= profile.size() || pg->mapping != LPEPowerGradient::PARALLEL || !pg->use_center ||
            (lane == 1 && !pg->inner_left.get()) || (lane == 3 && !pg->inner_right.get())) return Point(Geom::infinity(), Geom::infinity());
        auto cache = pg->geometry.lock();
        std::unique_ptr<NRStyleData> drawing;
        Strip const *samples;
        if (cache && cache->owner == item) samples = &cache->samples;
        else {
            drawing = std::make_unique<NRStyleData>(item->style);
            auto paint = ribbon(*drawing);
            if (!paint) return Point(Geom::infinity(), Geom::infinity());
            samples = &paint->parts.front().strip;
        }
        auto &k = profile[key];
        double u = pg->reverse ? 1-k[0] : k[0];
        auto it = std::lower_bound(samples->begin(), samples->end(), u,
                                   [](auto &s, double u) { return s.u < u; });
        if (it == samples->end()) return Point(Geom::infinity(), Geom::infinity());
        auto const &b = *it;
        auto const &a = it == samples->begin() ? b : *std::prev(it);
        double f = a.u == b.u ? 1 : (u-a.u)/(b.u-a.u);
        auto p = (1-f)*a.center + f*b.center;
        auto n = (1-f)*a.normal + f*b.normal;
        auto tip = (1-f)*a.tip + f*b.tip;
        auto l = std::lerp(a.neg, b.neg, f), r = std::lerp(a.pos, b.pos, f);
        if (std::min(l, r) < 1e-6) return Point(Geom::infinity(), Geom::infinity());
        if (move) {
            auto axis = n;
            // At a trimmed join the ruler bends at the spine. Project
            // onto the closest half, including when dragging across it.
            if (tip != Point(0, 0)) {
                auto error = [&](Point v) {
                    auto t = Geom::dot(*move-p, v) / std::max(1e-12, Geom::dot(v, v));
                    return Geom::L2(*move-p-std::max(0., t)*v);
                };
                axis += error(tip-n) < error(tip+n) ? -tip : tip;
            }
            auto distance = Geom::dot(*move-p, axis);
            if (a.bevel || b.bevel) {
                auto scale = Geom::dot(axis, axis);
                if (scale < 1e-12) return Point(Geom::infinity(), Geom::infinity());
                distance /= scale;
            }
            auto x = .5 + .5*distance/(distance < 0 ? l : r);
            auto [low, high] = StripCurve::range(profile, key, lane, false, pg->inner_left.get(), pg->inner_right.get());
            k[lane] = std::clamp(x, low, high);
            pg->canvas_side = lane == 2 ? 1 : lane == 1 ? 3 : 4;
            pg->selected_station = key;
            pg->setProfile(profile);
            pg->update_helperpath();
        }
        double v = 2*k[lane]-1;
        return p + (v*n + std::abs(v)*tip)*(v < 0 ? l : r);
    }

public:
    StripHandle(LPEPowerGradient *pg, size_t key, unsigned lane)
        : LPEKnotHolderEntity(pg), key(key), lane(lane) {}
    Point knot_get() const override { return locate(nullptr); }
    void knot_set(Point const &p, Point const &, unsigned) override { locate(&p); }
};

void LPEPowerGradient::addKnotHolderEntities(KnotHolder *holder, SPItem *item)
{
    if (mapping != PARALLEL || !use_center) return;
    auto keys = profile();
    auto path = dynamic_cast<SPShape *>(item);
    auto curve = path ? path->curveForEdit() : nullptr;
    if (curve && !curve->get_pathvector().empty() && curve->get_pathvector().front().closed() &&
        keys.front()[0] == 0 && keys.back()[0] == 1) keys.pop_back();
    for (size_t i = 0; i < keys.size(); ++i) {
        for (unsigned lane : {1u, 2u, 3u}) {
            if ((lane == 1 && !inner_left.get()) || (lane == 3 && !inner_right.get())) continue;
            auto knot = new StripHandle(this, i, lane);
            knot->create(nullptr, item, holder, CANVAS_ITEM_CTRL_TYPE_LPE, "PowerGradient",
                         _("Drag across the width to position this strip"));
            holder->add(knot);
        }
    }
}

void LPEPowerGradient::addCanvasIndicators(SPLPEItem const *item, std::vector<Geom::PathVector> &out)
{
    if (!overlay || !isVisible()) return;
    NRStyleData drawing(item->style);
    auto paint = ribbon(drawing);
    Geom::PathVector marks;
    auto mark = [&](Point p, Point q) {
        Geom::Path line(p);
        line.appendNew<Geom::LineSegment>(q);
        marks.push_back(line);
    };
    auto path = dynamic_cast<SPShape const *>(item);
    Outline outlines;
    if (path && path->curve() && path->hasPathEffectOfType(POWERSTROKE)) {
        for (auto const &part : path->curve()->get_pathvector()) {
            auto line = polyline(part);
            if (line.size() < 2) continue;
            if (line.front() != line.back()) line.push_back(line.front());
            outlines.push_back(std::move(line));
        }
    }
    auto boundariesFor = [&](size_t first, size_t count) {
        return first + count <= outlines.size() ? std::span(outlines).subspan(first, count) : std::span<Line>{};
    };
    if (paint) for (auto const &part : paint->parts) {
        auto const &s = part.strip;
        auto boundaries = boundariesFor(part.first, part.count);
        for (size_t i = 1; i < s.size(); ++i) {
            auto &a = s[i-1], &b = s[i];
            auto d = b.center-a.center;
            if (Geom::L2(d) < 1e-7) continue;
            // Edge running backwards, radius exceeding bend radius or a
            // sudden switch between competing boundary intersections.
            bool ambiguous = false;
            if (!boundaries.empty() && b.u > 0 && b.u < 1) {
                widths(boundaries, b.center, b.normal, (a.neg+a.pos)/2, &ambiguous);
            }
            if (ambiguous || Geom::dot(d,b.at(-1)-a.at(-1)) < 0 || Geom::dot(d,b.at(1)-a.at(1)) < 0 ||
                Geom::L2(a.normal-b.normal)*std::max(b.neg,b.pos) > Geom::L2(d) ||
                std::abs(a.neg-b.neg)+std::abs(a.pos-b.pos) > 4*Geom::L2(d))
                mark(b.at(-1), b.at(1));
        }
    }
    // Mark missing matches even when the failed render supplied no strip.
    if (!paint && path && path->curveBeforeLPE() && !outlines.empty()) {
        size_t next = 0;
        for (auto const &part : path->curveBeforeLPE()->get_pathvector()) {
            if (part.empty()) continue;
            auto spine = polyline(part);
            size_t count = part.closed() ? 2 : 1;
            auto boundaries = boundariesFor(next, count);
            next += count;
            for (size_t i = 1; i < spine.size(); ++i) {
                auto p = spine[i-1], q = spine[i];
                auto n = Geom::unit_vector(q-p);
                auto hit = widths(boundaries, (p+q)/2, Point(-n.y(),n.x()), -1);
                if (hit.first < 0 || !std::isfinite(hit.first + hit.second)) mark(p, q);
            }
        }
    }
    // Check individual outline contours for self-intersections.
    if (path && path->curve()) {
        for (auto const &part : path->curve()->get_pathvector()) {
            auto line = polyline(part);
            for (size_t i = 1; i < line.size(); ++i) {
                for (size_t j = i+2; j < line.size(); ++j) {
                    auto a = line[i-1], b = line[i], c = line[j-1], d = line[j];
                    if (i == 1 && j+1 == line.size() && a == d) continue;
                    // Half-open segments count a crossing at a node once.
                    auto denom = Geom::cross(b-a,d-c);
                    if (std::abs(denom) < 1e-12) continue;
                    double t = Geom::cross(c-a,d-c)/denom, u = Geom::cross(c-a,b-a)/denom;
                    if (t >= 0 && t < 1 && u >= 0 && u < 1) {
                        auto intersection = a + t*(b-a);
                        for (auto dir : {Geom::unit_vector(b-a), Geom::unit_vector(d-c)}) {
                            auto size = std::max(Geom::L2(b-a), Geom::L2(d-c));
                            mark(intersection-size*dir, intersection+size*dir);
                        }
                    }
                }
            }
        }
    }
    if (!marks.empty()) out.push_back(std::move(marks));
}

std::string LPEPowerGradient::diagnostic(SPShape *path)
{
    if (!isVisible()) return {};
    NRStyleData drawing(path->style);
    auto found = failures.find(path->getId() ? path->getId() : "(unnamed)");
    if (found == failures.end()) return {};
    return found->first + " — " + found->second;
}

} // namespace Inkscape::LivePathEffect
