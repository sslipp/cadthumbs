#include "app.h"

#include <cmath>
#include <cstring>

// The preview needs something to draw before the user picks a file of their
// own. Shipping a model file just for that seemed silly, so here is a little
// bracket built from a plate, a tube, a gusset and two studs.

namespace {

struct P {
    float x, y, z;
};

class Stl {
public:
    Stl() : bytes_(84, 0) {}

    void triangle(P a, P b, P c)
    {
        const float values[12] = { 0, 0, 0, a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z };
        const std::size_t at = bytes_.size();
        bytes_.resize(at + 50, 0);
        std::memcpy(bytes_.data() + at, values, sizeof values);
        ++count_;
    }
    void quad(P a, P b, P c, P d)
    {
        triangle(a, b, c);
        triangle(a, c, d);
    }
    void box(P lo, P hi)
    {
        const P v[8] = { { lo.x, lo.y, lo.z }, { hi.x, lo.y, lo.z }, { hi.x, hi.y, lo.z }, { lo.x, hi.y, lo.z },
                         { lo.x, lo.y, hi.z }, { hi.x, lo.y, hi.z }, { hi.x, hi.y, hi.z }, { lo.x, hi.y, hi.z } };
        quad(v[3], v[2], v[1], v[0]);
        quad(v[4], v[5], v[6], v[7]);
        quad(v[0], v[1], v[5], v[4]);
        quad(v[1], v[2], v[6], v[5]);
        quad(v[2], v[3], v[7], v[6]);
        quad(v[3], v[0], v[4], v[7]);
    }
    // Upright cylinder; a non-zero `bore` makes it a tube.
    void cylinder(float cx, float cy, float z0, float z1, float radius, float bore, int segments)
    {
        const float step = 6.2831853f / static_cast<float>(segments);
        for (int i = 0; i < segments; ++i) {
            const float a0 = step * static_cast<float>(i), a1 = step * static_cast<float>(i + 1);
            const float c0 = std::cos(a0), s0 = std::sin(a0), c1 = std::cos(a1), s1 = std::sin(a1);
            const auto ring = [&](float r, float c, float s, float z) { return P { cx + r * c, cy + r * s, z }; };

            quad(ring(radius, c0, s0, z0), ring(radius, c1, s1, z0), ring(radius, c1, s1, z1), ring(radius, c0, s0, z1));
            if (bore > 0) {
                quad(ring(bore, c1, s1, z0), ring(bore, c0, s0, z0), ring(bore, c0, s0, z1), ring(bore, c1, s1, z1));
                quad(ring(bore, c0, s0, z1), ring(radius, c0, s0, z1), ring(radius, c1, s1, z1), ring(bore, c1, s1, z1));
            } else {
                triangle({ cx, cy, z1 }, ring(radius, c0, s0, z1), ring(radius, c1, s1, z1));
            }
        }
    }

    std::vector<std::uint8_t> finish()
    {
        std::memcpy(bytes_.data() + 80, &count_, 4);
        return std::move(bytes_);
    }

private:
    std::vector<std::uint8_t> bytes_;
    std::uint32_t count_ = 0;
};

} // namespace

std::vector<std::uint8_t> sampleModel()
{
    Stl stl;
    stl.box({ -34, -22, 0 }, { 34, 22, 6 });
    stl.cylinder(-12, 0, 6, 34, 14, 9.5f, 64);

    // gusset between the tube and the plate
    const P a0 { 0, -2.5f, 6 }, b0 { 26, -2.5f, 6 }, c0 { 0, -2.5f, 27 };
    const P a1 { 0, 2.5f, 6 }, b1 { 26, 2.5f, 6 }, c1 { 0, 2.5f, 27 };
    stl.triangle(a0, b0, c0);
    stl.triangle(a1, c1, b1);
    stl.quad(b0, b1, c1, c0);

    stl.cylinder(25, 14, 6, 12, 4.5f, 0, 32);
    stl.cylinder(25, -14, 6, 12, 4.5f, 0, 32);
    return stl.finish();
}
