// SpeedForce - the colours of the lightning and of the trail (1.0.0; one each and any colour at all since 1.1.0). One
// colour is chosen; every shade follows from it: the bolts, the streaks, the sparks, the light on the world, the head-up
// display and the menu.
//
// All effects are written in warm tones between red and yellow. A warm tone is taken apart into its white share, its
// strength and its place between red (0), orange (0.5) and yellow (1); the last one is looked up in the three stops of
// the chosen colour. With orange the stops are red, orange and yellow themselves, so nothing changes at all.
//
// Light can only be added to a picture, and black light is none. So a dark colour does the opposite: what the effect
// would light up, it covers (dark() says how much), and black lightning is black by day too, with a thin pale rim.
#pragma once
#include <cstdint>

struct ID3D11Device;
struct ID3D11DeviceContext;

namespace sf::tone {
enum { kOrange, kRed, kYellow, kBlue, kPurple, kGreen, kWhite, kBlack, kCustom, kCount };
enum Part { kBolts, kTrail, kParts };
void set(Part p, int which, uint32_t rgb);         // RGB 0xRRGGBB: for kCustom
int version();                                     // counts up with every change
void warm(float& r, float& g, float& b, Part p = kBolts);  // a warm tone in, the chosen colour's tone out (cool and grey ones stay)
void readable(float& r, float& g, float& b);       // the same for what has to be read (display, menu): never darker than half
void light(int& r, int& g, int& b);                // the same for the game's lights, 0..255
float value(Part p = kBolts);                      // how bright the colour is: 1 .. 0 black
float dark(Part p = kBolts);                       // how much of what it would light it covers instead: 0 .. 1
void night(float amount);                         // 0 by day, 1 by night: the pale edge of a dark colour is stronger then
float night();
extern const char kHlsl[];                         // to be put before a pixel shader: float3 tone(float3), float3 accent(), float tv(), float td()
void bind(ID3D11Device* dev, ID3D11DeviceContext* ctx);  // the pixel shader's buffer (b5): the bolts' colour
void release();

void hsv(float h, float s, float v, float out[3]);  // H in degrees, all the rest 0..1
void toHsv(uint32_t rgb, float& h, float& s, float& v);
uint32_t fromHsv(float h, float s, float v);
uint32_t shown(int which, uint32_t rgb);           // the one colour that stands for a choice (the menu's little square)
void shades(uint32_t rgb, float out[3][3]);        // a colour of one's own: its deep, main and light shade, full bright
}  // namespace sf::tone
