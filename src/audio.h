// SpeedForce's sounds (Phase 6): all made by tools/make_sounds.py (synthesized, nothing copied), played with XAudio2.
#pragma once

namespace sf::audio {
void init();                       // once: loads the sounds
void tick(bool on, float kmh, float limitKmh, float intensity, float dt);  // every script tick: the loops
void transform(bool on);           // the bang of the change
void charge();                     // the charge-up before a change from standing
void level(int level);
void zap(float intensity);
void slow(bool on);                // the speedster: the world brakes (a deep whoom) or picks up again
void slowAmount(float amount);     // 0..1: how slow the world is now, for the heartbeat
void water(float amount);         // 0..1: running on water (the hiss)
void phase(bool on);               // phasing: the vibration begins or ends
void phaseThrough();              // ... he glides through a door
void phaseAmount(float amount, float in);  // 0..1 each: how much he vibrates, and how deep in a door he is
void arrive();                    // the navigation: the destination is reached
void swing(float v);              // the attacks: a blow through the air,
void hit(float v, float pitch);   // ... one of many blows that lands,
void fist(int part, float v);    // ... a fist: to the head, the body, from below, from the side,
void whip(float v);              // ... an arm too fast to be seen,
void boom(float v);              // ... the last blow, that cracks the air,
void stab(bool in);              // ... the hand into the chest and out again,
void dash(float v);              // ... he rushes up,
void bullet(float v);            // a bullet hits him (hurt.cpp),

void impact(float v);             // ... the heavy one,
void thunder(float v);            // ... the lightning thrown,
void blast(float v);              // ... and where it goes off
void hand(float amount);          // 0..1: the buzz of a charged or vibrating hand
void onUnload();
bool ready();
}  // namespace sf::audio
