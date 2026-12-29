// SpeedForce - his movements as poses: the run at speed and the keys of the attacks. Only numbers, no game.
#pragma once
#include "pose.h"

namespace sf::moves {
using pose::Pose;
// The run. PHASE 0..1 is one cycle (two steps), K 0 a jog .. 1 flat out, LEAN how much of the forward lean is his own
// (the carrier leans the whole figure too).
Pose run(float phase, float k, float lean);
float cadence(float speed);  // cycles a second at this pace (m/s)
Pose guard();                // ready to strike, the left foot in front
Pose brake();                // sliding to a stop
float smooth(float v);       // 0..1 eased at both ends
struct Key { float t; Pose p; char ease; };  // ease INTO this key: 's' soft, 'i' starts slow, 'o' ends slow, 'l' even
Pose sample(const Key* k, int n, float t);
Pose mirror(const Pose& p);
}  // namespace sf::moves
