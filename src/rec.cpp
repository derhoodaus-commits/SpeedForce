// SpeedForce - the frame recorder (tests): for some seconds every tick's positions of the player, his
// carrier and the camera on screen, with the frame's time, written as a CSV into mods\SpeedForce. tools\judder.py turns it
// into numbers: how unevenly he moves from frame to frame, and how much he jerks against the camera.
#include "common.h"
#include "movement.h"
#include "rec.h"
#include "gfx.h"
#include "fx.h"
#include <vector>
#include <string>
#include <cstdio>

namespace sf::rec {
namespace {
struct Row {
    double t;
    float dt, ft;
    int frame;
    float p[3], c[3], cam[3], rot[3], fov, kmh, cmd, run, ts, hag, hip[3];
    int riding, scripted;
    float nominal;     // what the game itself takes for his (or his car's) speed, km/h
    float limb[5][3];  // hands, feet and head as seen from his own body: how far along a movement is
};
std::vector<Row> g_rows;
double g_until = 0;
std::wstring g_path;
bool g_on = false;

void write() {
    FILE* f = nullptr;
    if (_wfopen_s(&f, g_path.c_str(), L"w") || !f) return log("rec: could not write the file");
    fprintf(f, "t,dt,ft,frame,px,py,pz,cx,cy,cz,camx,camy,camz,rx,ry,rz,fov,kmh,cmd,run,ts,hag,riding,scripted,hx,hy,hz,lhx,lhy,lhz,rhx,rhy,rhz,lfx,lfy,lfz,rfx,rfy,rfz,hdx,hdy,hdz,nominal\n");
    for (const Row& r : g_rows) {
        fprintf(f, "%.5f,%.5f,%.5f,%d,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.4f,%.5f,%.5f,%.5f,%.2f,%.2f,%.2f,%.2f,%.3f,%.3f,%d,%d,%.4f,%.4f,%.4f", r.t, r.dt, r.ft,
                r.frame, r.p[0], r.p[1], r.p[2], r.c[0], r.c[1], r.c[2], r.cam[0], r.cam[1], r.cam[2], r.rot[0], r.rot[1], r.rot[2], r.fov, r.kmh, r.cmd,
                r.run, r.ts, r.hag, r.riding, r.scripted, r.hip[0], r.hip[1], r.hip[2]);
        for (const auto& l : r.limb) fprintf(f, ",%.4f,%.4f,%.4f", l[0], l[1], l[2]);
        fprintf(f, ",%.2f\n", r.nominal);
    }
    fclose(f);
    log("rec: %d frames written", static_cast<int>(g_rows.size()));
    g_rows.clear();
}
}  // namespace

void start(float seconds, const char* name) {
    g_rows.clear();
    g_rows.reserve(static_cast<size_t>(seconds * 200) + 64);
    std::string n = name && *name ? name : "rec";
    g_path = dir() + L"SpeedForce\\" + std::wstring(n.begin(), n.end()) + L".csv";
    g_until = now() + seconds;
    g_on = true;
    log("rec: recording %.1f s as %s.csv", seconds, n.c_str());
}

bool active() { return g_on; }

void tick(double t, float dt) {
    if (!g_on) return;
    const Ped p = me();
    if (p.valid() && g_rows.size() < 200000) {
        Row r{};
        r.t = t, r.dt = dt, r.ft = MISC::GET_FRAME_TIME(), r.frame = MISC::GET_FRAME_COUNT();
        const Vector3 a = ENTITY::GET_ENTITY_COORDS(p, FALSE);
        r.p[0] = a.x, r.p[1] = a.y, r.p[2] = a.z;
        Vector3 c = a;
        r.riding = move::carrierPos(c) ? 1 : 0;
        r.c[0] = c.x, r.c[1] = c.y, r.c[2] = c.z;
        const Vector3 cam = CAM::GET_FINAL_RENDERED_CAM_COORD();
        r.cam[0] = cam.x, r.cam[1] = cam.y, r.cam[2] = cam.z;
        const Vector3 rot = CAM::GET_FINAL_RENDERED_CAM_ROT(2);
        r.rot[0] = rot.x, r.rot[1] = rot.y, r.rot[2] = rot.z;
        r.fov = CAM::GET_FINAL_RENDERED_CAM_FOV();
        const move::Debug& d = move::debug();
        r.kmh = move::speed() * 3.6f, r.cmd = d.cmdKmh, r.run = move::heading(), r.ts = move::worldScale(), r.hag = d.height;
        r.scripted = cam::rendering() ? 1 : 0;
        const gfx::Frame& fr = fx::lastFrame();
        if (fr.haveBones) memcpy(r.hip, fr.bone[gfx::bPelvis], sizeof(r.hip));
        static const char* const kLimb[5] = {"SKEL_L_Hand", "SKEL_R_Hand", "SKEL_L_Foot", "SKEL_R_Foot", "SKEL_Head"};
        for (int i = 0; i < 5; i++) {
            const int b = ENTITY::GET_ENTITY_BONE_INDEX_BY_NAME(p, static_cast<int>(joaat(kLimb[i])));
            if (b <= 0) continue;
            const Vector3 o = ENTITY::GET_OFFSET_FROM_ENTITY_GIVEN_WORLD_COORDS(p, ENTITY::GET_WORLD_POSITION_OF_ENTITY_BONE(p, b));
            r.limb[i][0] = o.x, r.limb[i][1] = o.y, r.limb[i][2] = o.z;
        }
        const Vehicle car = PED::IS_PED_IN_ANY_VEHICLE(p, FALSE, FALSE, FALSE) ? PED::GET_VEHICLE_PED_IS_USING(p, FALSE) : Vehicle{};
        r.nominal = (car.valid() ? ENTITY::GET_ENTITY_SPEED(car) : ENTITY::GET_ENTITY_SPEED(p)) * 3.6f;
        g_rows.push_back(r);
    }
    if (t >= g_until) {
        g_on = false;
        write();
    }
}
}  // namespace sf::rec
