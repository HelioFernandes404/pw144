#include "features/flight_shape.h"

#include <algorithm>

namespace tcg::features {

void shapeFlight(const FlightShape& shape, FlightPlan& plan, const platform::Vec3& from) {
  if (plan.landAtEnd)
    if (auto open = openLanding(shape.ground, shape.obstacles, {plan.goal.x, plan.goal.z})) {
      plan.goal.x = static_cast<float>(open->x);
      plan.goal.z = static_cast<float>(open->z);
      plan.arriveM = std::min(plan.arriveM > 0 ? plan.arriveM : 3.0, 3.0);  // the open place can be small
    }
  auto top = highestGround(withObstacles(shape.ground, shape.obstacles), {from.x, from.z}, {plan.goal.x, plan.goal.z});
  if (top) plan.cruiseY = std::max(from.y + shape.altitudeM, *top + shape.clearanceM);
}

}  // namespace tcg::features
