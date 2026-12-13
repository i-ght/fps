#pragma once

/* World units are metres. x = east, y = north, angle 0 = east, counter-clockwise. */

struct Vec2 { float x, y; };

/* How far p is inside the line a-b. Negative = past it. */
float inside_distance(const struct Vec2 a, const struct Vec2 b, const struct Vec2 p);

/* How far along a-b the point p is: 0 = at a, 1 = at b. */
float along(const struct Vec2 a, const struct Vec2 b, const struct Vec2 p);
