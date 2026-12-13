#include "geometry.h"

#include <math.h>

float inside_distance(const struct Vec2 a, const struct Vec2 b, const struct Vec2 p)
{
    const float dx = b.x - a.x, dy = b.y - a.y;
    return (dy * (p.x - a.x) - dx * (p.y - a.y)) / sqrtf(dx * dx + dy * dy);
}

float along(const struct Vec2 a, const struct Vec2 b, const struct Vec2 p)
{
    const float dx = b.x - a.x, dy = b.y - a.y;
    return (dx * (p.x - a.x) + dy * (p.y - a.y)) / (dx * dx + dy * dy);
}
