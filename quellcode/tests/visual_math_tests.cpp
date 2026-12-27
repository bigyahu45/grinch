// Directions on the radar and at the screen edge, projectile flight, color blending.
#include "core/math.h"
#include "core/theme.h"
#include <cstdio>

using namespace grinch;
static int failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL line %d: %s\n", __LINE__, #c); ++failures; } } while (0)
static bool near(float a, float b, float eps = 0.01f) { return std::fabs(a - b) < eps; }

int main() {
  // map: yaw 0 looks to +z, 90 to -x. In front is up (y < 0), right is x > 0.
  Vec2 p = mapOffset(Vec3(0, 0, 5), 0);
  CHECK(near(p.x, 0) && near(p.y, -5));
  p = mapOffset(Vec3(-5, 0, 0), 0);                      // west is on the right when looking south
  CHECK(near(p.x, 5) && near(p.y, 0));
  p = mapOffset(Vec3(-5, 0, 0), 90);
  CHECK(near(p.x, 0) && near(p.y, -5));
  p = mapOffset(Vec3(0, 0, 5), 90);
  CHECK(near(p.x, -5) && near(p.y, 0));

  // the way to a point is right for what is behind the camera, too, and agrees with the screen in front
  CameraInfo cam;
  cam.eye = Vec3(0, 64, 0);
  CHECK(cam.towards(Vec3(-3, 64, -5)).x > 0.9f);
  CHECK(cam.towards(Vec3(3, 64, -5)).x < -0.9f);
  CHECK(cam.towards(Vec3(0, 90, -5)).y < -0.9f);
  Vec2 sp;
  CHECK(cam.worldToScreen(Vec3(-3, 64, 5), sp) && sp.x > cam.screenW / 2 && cam.towards(Vec3(-3, 64, 5)).x > 0.9f);
  CHECK(near(cam.towards(Vec3(0, 64, -5)).length(), 1.f));

  // one tick of a pearl and of an arrow
  Vec3 pos, vel(1, 0, 0);
  projectileTick(pos, vel, 0.03f, 0.99f, true);
  CHECK(near(pos.x, 0.99f, 1e-4f) && near(pos.y, -0.0297f, 1e-4f));
  pos = Vec3(); vel = Vec3(1, 0, 0);
  projectileTick(pos, vel, 0.05f, 0.99f, false);
  CHECK(near(pos.x, 1.f, 1e-4f) && near(pos.y, 0.f, 1e-4f) && near(vel.y, -0.05f, 1e-4f));
  CHECK(near(bowPower(20), 1.f) && near(bowPower(40), 1.f) && near(bowPower(10), 0.4167f));

  // the health bar runs from the low to the high color, also where a channel falls
  CHECK(theme::mix(0xFFFF4A4A, 0xFF78F58C, 1.f) == 0xFF78F58C && theme::mix(0xFFFF4A4A, 0xFF78F58C, 0.f) == 0xFFFF4A4A);
  CHECK(theme::mix(0xFFFF0000, 0xFF0000FF, 0.5f) == 0xFF800080);

  if (failures) return 1;
  std::puts("Visual math checks passed");
  return 0;
}
