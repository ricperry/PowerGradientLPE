// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <set>
#include <utility>
#include <vector>

namespace Inkscape::LivePathEffect {

// All four gaps (including the two edges) use the same Bernstein basis.
class StripCurve {
public:
    using Station = std::array<double, 4>; // along, inner left, center, inner right
    using Profile = std::vector<Station>;
    static constexpr double gap = .005, step = .001;
    Profile keys;
    Profile slopes;
    bool smooth = false, closed = false;

    static std::pair<double, double> range(Profile const &rows, size_t i, int axis,
                                           bool loop, bool left, bool right) {
        auto k = rows[i];
        if (!axis) {
            // Keep a legacy 0/1 seam alias editable, but never create one.
            double low = i ? rows[i-1][0]+step : loop ? std::max(0.,rows.back()[0]-1+step) : 0.;
            double high = i+1 < rows.size() ? rows[i+1][0]-step
                                           : loop ? std::min(1.,1+rows.front()[0]-step) : 1.;
            return {std::min(low,k[0]), std::max(high,k[0])};
        }
        return {axis == 1 ? gap : axis == 2 && !left ? .01 : k[axis-1]+gap,
                axis == 3 ? 1-gap : axis == 2 && !right ? .99 : k[axis+1]-gap};
    }

    static void move(Profile &keys, size_t i, int axis, double value, bool loop, bool left, bool right) {
        auto [lo, hi] = range(keys, i, axis, loop, left, right);
        value = std::clamp(value, lo, std::max(lo, hi));
        if (loop && !axis && keys.front()[0] == 0 && keys.back()[0] == 1) {
            // A 0/1 pair aliases one seam. Detaching either endpoint must
            // immediately leave space for a distinct station across the seam.
            if (i == 0 && value > 0) value = std::max(value, step);
            if (i+1 == keys.size() && value < 1) value = std::min(value, 1-step);
            if (value < lo || value > hi) return;
        }
        keys[i][axis] = value;
    }

    StripCurve() = default;
    StripCurve(Profile rows, bool cubic, bool loop, std::set<double> const &splits = {})
        : keys(std::move(rows)), smooth(cubic), closed(loop)
    {
        if (keys.empty()) keys.push_back({.5,.25,.5,.75});
        if (closed && keys.front()[0] == 0 && keys.back()[0] == 1) keys.pop_back();
        // Inserting an evaluated point must not change automatic tangents.
        // Retain the parent spans only if every subdivision still lies on them.
        if (smooth && !splits.empty()) {
            Profile base;
            for (auto k : keys) if (!splits.count(k[0])) base.push_back(k);
            if (!base.empty() && base.size() < keys.size()) {
                StripCurve parent(std::move(base), true, loop);
                if (std::all_of(keys.begin(), keys.end(), [&](auto const &k) {
                    auto y = parent.at(k[0]);
                    for (int j = 1; j <= 3; ++j) if (std::abs(y[j]-k[j]) > 1e-12) return false;
                    return true;
                })) {
                    *this = std::move(parent);
                    return;
                }
            }
        }
        if (smooth && keys.size() > 1) tangents();
    }

    Station at(double u) const {
        auto b = std::lower_bound(keys.begin(), keys.end(), u, [](auto const &k, double t){ return k[0] < t; });
        auto result = b == keys.end() ? keys.back() : *b;
        result[0] = u;
        if (keys.size() == 1 || (b != keys.end() && u == (*b)[0]) ||
            (!closed && (b == keys.begin() || b == keys.end()))) return result;
        size_t i = b == keys.begin() ? keys.size()-1 : b-keys.begin()-1;
        size_t j = (i+1)%keys.size();
        double x = keys[i][0] - (b == keys.begin());
        double h = keys[j][0]+(b == keys.end())-x;
        double t = (u-x)/h;
        for (int k = 1; k <= 3; ++k) {
            double a = keys[i][k], d = keys[j][k];
            if (!smooth) {
                result[k] = std::lerp(a, d, t);
                continue;
            }
            double p = a + h*slopes[i][k]/3, q = d - h*slopes[j][k]/3;
            double m = std::lerp(p, q, t);
            result[k] = std::lerp(std::lerp(std::lerp(a,p,t), m, t),
                                  std::lerp(m, std::lerp(q,d,t), t), t);
        }
        return result;
    }

    // Approximate geometry for guides and fitting, independently of color knots.
    // Bound deviation from the chord by the two interior control deviations.
    void probes(std::set<double> &out, bool reverse) const {
        if (!smooth || keys.size() < 2) return;
        for (size_t i = 0; i+1 < keys.size()+closed; ++i) {
            size_t j = (i+1)%keys.size();
            double h = keys[j][0] + (j == 0) - keys[i][0], error = 0;
            for (int k = 1; k <= 3; ++k) {
                double dy = keys[j][k]-keys[i][k];
                for (auto l : {i,j}) error = std::max(error, std::abs(h*slopes[l][k]-dy));
            }
            // For n equal pieces the second derivative bound falls as 1/n².
            int n = std::clamp(3*int(std::ceil(std::sqrt(error/.001)/3)), 3, 48);
            for (int l = 1; l < n; ++l) {
                double u = keys[i][0]+h*l/n;
                if (u >= 1) u -= 1;
                out.insert(reverse ? 1-u : u);
            }
        }
    }

private:
    void tangents() {
        auto n = keys.size();
        slopes.resize(n);
        for (size_t i = 0; i < n; ++i) {
            auto const &a = keys[(i+n-1)%n], &b = keys[i], &c = keys[(i+1)%n];
            double h = i ? b[0]-a[0] : closed ? b[0]+1-a[0] : 0;
            double g = i+1 < n ? c[0]-b[0] : closed ? c[0]+1-b[0] : 0;
            std::array<double,5> m{}, lo{}, hi{}, back{}, forward{};
            for (int k = 1; k <= 3; ++k) {
                double p = h ? (b[k]-a[k])/h : 0, q = g ? (c[k]-b[k])/g : 0;
                // Nonuniform PCHIP. Flat extrema and joins to constant holds
                // have zero derivative. Endpoints on the boundary use secants.
                if (p*q > 0) m[k] = 3*(h+g)/((2*g+h)/p+(g+2*h)/q);
                else if (!h && b[0] == 0) m[k] = q;
                else if (!g && b[0] == 1) m[k] = p;
                lo[k] = std::min(m[k], 0.);
                hi[k] = std::max(m[k], 0.);
            }
            // With edge slopes fixed at zero, each gap gives
            // -forward[k] <= m[k]-m[k-1] <= back[k]. Propagate feasible
            // intervals backwards, then pick the closest feasible slope.
            // Zero is always feasible. Only shrink, never flip a derivative.
            for (int k = 4; k >= 1; --k) {
                double slack = 3*std::max(0., (k == 4 ? 1. : b[k])-(k == 1 ? 0. : b[k-1])-gap);
                back[k] = h ? slack/h : INFINITY;
                forward[k] = g ? slack/g : INFINITY;
                lo[k-1] = std::max(lo[k-1], lo[k]-back[k]);
                hi[k-1] = std::min(hi[k-1], hi[k]+forward[k]);
            }
            for (int k = 1; k <= 3; ++k) {
                auto low = std::max(lo[k], m[k-1]-forward[k]);
                auto high = std::min(hi[k], m[k-1]+back[k]);
                slopes[i][k] = m[k] = std::clamp(m[k], low, std::max(low, high));
            }
        }
    }
};

} // namespace Inkscape::LivePathEffect
