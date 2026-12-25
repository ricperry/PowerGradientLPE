// SPDX-License-Identifier: GPL-2.0-or-later
#include "../src/powergradient-profile.h"
#include <cassert>
#include <random>
#include <iostream>

using Curve = Inkscape::LivePathEffect::StripCurve;
using Profile = Curve::Profile;

void check(Curve const &c)
{
    auto n = c.keys.size();
    for (auto k : c.keys) assert(c.at(k[0]) == k);
    if (n < 2) return;
    for (size_t i = 0; i+1 < n+c.closed; ++i) {
        auto j = (i+1)%n;
        auto a = c.keys[i], b = c.keys[j];
        double h = b[0]+(j == 0)-a[0];
        assert(h >= .001-1e-12);
        double p = 0, q = 0;
        for (int k = 1; k <= 3; ++k) {
            double u = a[k]+h*c.slopes[i][k]/3, v = b[k]-h*c.slopes[j][k]/3;
            // Check both inner Bernstein coefficients of each gap, including
            // the wrapped segment. End coefficients are the authored gaps.
            assert(u-p >= .005-1e-12 && v-q >= .005-1e-12);
            for (auto y : {u,v}) assert(y >= std::min(a[k], b[k])-1e-12 && y <= std::max(a[k], b[k])+1e-12);
            if (j || c.closed) {
                auto l = (j+1)%n;
                if (l || c.closed) {
                    double g = c.keys[l][0]+(l == 0)-b[0];
                    double w = b[k]+g*c.slopes[j][k]/3;
                    assert(std::abs(3*(b[k]-v)/h-3*(w-b[k])/g) < 1e-9);
                }
            }
            double t = a[0]+.5*h;
            assert(std::abs(c.at(t >= 1 ? t-1 : t)[k]-(a[k]+3*u+3*v+b[k])/8) < 1e-10);
            p = u;
            q = v;
        }
        assert(p <= .995+1e-12 && q <= .995+1e-12);
    }
}

int main()
{
    Profile trap{{0,.10,.50,.80},{.3,.49,.50,.80},{.6,.49,.50,.80},{.9,.10,.50,.80}};
    Curve safe(trap,true,false);
    check(safe);
    assert(safe.at(.45)[1] == .49);
    Profile run{{.1,.005,.01,.015},{.101,.1,.105,.11},{.35,.23,.34,.43},
                {.7,.44,.62,.78},{.91,.985,.99,.995}};
    Curve c(run,true,false);
    check(c);
    for (int k=1;k<=3;++k) {
        assert(c.slopes[2][k] > 0 && c.slopes[3][k] > 0);
        assert(c.slopes.front()[k] == 0 && c.slopes.back()[k] == 0);
        assert(c.at(0)[k] == run.front()[k] && c.at(1)[k] == run.back()[k]);
    }
    for (bool closed : {false,true}) {
        Curve parent(run,true,closed);
        auto extra = run;
        extra.insert(extra.begin()+3, parent.at(.54));
        extra.push_back(parent.at(.96));
        Curve child(extra,true,closed,{.54,.96});
        assert(child.keys == run);
        for (int i=0;i<=1000;i++) assert(child.at(i/1000.) == parent.at(i/1000.));
        extra.pop_back();
        assert(Curve(extra,true,closed,{.54}).keys == run);
        extra[3][2] += .01;
        assert(Curve(extra,true,closed,{.54}).keys == extra);
        check(parent);
    }
    trap.push_back({1,.3,.6,.7});
    Curve loop(trap,true,true);
    check(loop);
    assert(loop.keys.size() == 4);
    Curve::move(trap, 0, 0, .0001, true, true, true);
    assert(trap.front()[0] == .001);
    Curve::move(trap, 2, 0, .95, true, true, true);
    assert(std::abs(trap[2][0]-.899) < 1e-12);
    Curve::move(trap, 2, 1, .95, true, true, true);
    assert(trap[2][1] == .495);
    check(Curve(trap,true,true));
    // A common minimum-gap station with unequal incoming and outgoing
    // rates forces both moving neighbors to agree on a nonzero tangent.
    Curve joint({{0,.1,.3,.7},{.25,.4,.405,.8},{.8,.46,.72,.9}}, true, false);
    check(joint);
    assert(joint.slopes[1][1] > 0 && std::abs(joint.slopes[1][1]-joint.slopes[1][2]) < 1e-12);
    Curve constant({{.1,.2,.5,.9},{.6,.2,.5,.9}}, true, true);
    check(constant);
    assert(constant.at(.9)[2] == .5);
    std::mt19937 gen(891);
    for (int trial=0;trial<3000;++trial) {
        std::set<int> xs;
        size_t n = 1+gen()%32;
        while (xs.size() < n) xs.insert(gen()%1000);
        Profile random;
        for (auto x : xs) {
            int a = 1+gen()%197, b = a+1+gen()%(198-a), d = b+1+gen()%(199-b);
            random.push_back({x*.001,a*.005,b*.005,d*.005});
        }
        check(Curve(random,true,false));
        check(Curve(random,true,true));
    }
    std::cout << "Open and periodic position coefficients, joins, holds and subdivisions passed.\n";
}
