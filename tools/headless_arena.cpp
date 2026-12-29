// Headless re-run of the Open Arena scene (scene 7) of antsim.cpp (main @ 7567e30).
// The scene-7 logic (entry, return labels, velocity planner with the Perna et al. turning
// rule, pheromone sensing/deposition/evaporation, border alignment, ant-ant contacts with
// friction) is copied from antsim.cpp; rendering, other scenes and unused constraints
// (density/viscosity and bonds are disabled in scene 7) are left out.
//
// Usage: headless_arena SEED CONTACTS EVAP VARIANT MINUTES OUTPREFIX [GAIN_A [P_ENTRY [SIGMA1 [SIGMA2]]]]
#include <cmath>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include <random>
#include <vector>
#include <string>
#include <algorithm>

static const float PI_F = 3.14159265358979f;
static const float timestep = 0.01f;
static const float gravity = 280.0f;
static const float RADIUS = 7.0f;
static const float BUCKET_WIDTH = 15.0f;
static const int solverIter = 4;
static const float particleFriction = 0.1512f;  // settings.txt, scene 7

static const float OPEN_ARENA_RADIUS = 3000.0f;
static const float OPEN_ARENA_NEST_RADIUS = 120.0f;
static const int OPEN_ARENA_COLONY_SIZE = 1000;
static const float OPEN_ARENA_ENTRY_PROB_PER_01S = 1.0f / 1000.0f;
static const double OPEN_ARENA_RETURN_RATE_PER_01S = 0.1 / 600.0;

static const float PHEROMONE_CELL_SIZE = 6.0f;
static const int PHEROMONE_GRID_RES = 1000;
static const float PHEROMONE_DEPOSITION_RATE = 1.0f;
static const float PHEROMONE_HALF_LIFE_SEC = 1800.0f;
static const float PHEROMONE_TURN_INTERVAL = 0.4f;
static const float PHEROMONE_TURN_GAIN = 30.8f;
static const float PHEROMONE_SIGMA1 = 50.0f;
static const float PHEROMONE_SIGMA2 = 15.0f;
static const float PHEROMONE_SENSE_RADIUS = 120.0f;
static const float T0_VARIANT = 10.53f;   // Perna et al. fit, no evaporation

struct PheromoneGrid {
    int width = PHEROMONE_GRID_RES, height = PHEROMONE_GRID_RES;
    float cellSize = PHEROMONE_CELL_SIZE;
    float originX = -OPEN_ARENA_RADIUS, originZ = -OPEN_ARENA_RADIUS;
    std::vector<float> cells;
    void clear() { cells.assign(width * height, 0.0f); }
    bool worldToCell(float x, float z, int &gx, int &gz) const {
        if (x * x + z * z > OPEN_ARENA_RADIUS * OPEN_ARENA_RADIUS) return false;
        gx = (int)floor((x - originX) / cellSize);
        gz = (int)floor((z - originZ) / cellSize);
        return (gx >= 0 && gx < width && gz >= 0 && gz < height);
    }
    // Identical to antsim.cpp: two 45 deg sectors centred 45 deg left/right, radius 2 cm.
    void sense(float x, float z, float forwardAngleDeg, float &leftSum, float &rightSum) const {
        senseGeneric(cells.data(), x, z, forwardAngleDeg, PHEROMONE_SENSE_RADIUS, 0.41421356f, 2.41421356f, leftSum, rightSum);
    }
    // Generic sector sum used both by the model (45 deg sectors) and by the analysis (90 deg front quadrants).
    void senseGeneric(const float *map, float x, float z, float forwardAngleDeg, float radius,
                      float tanMin, float tanMax, float &leftSum, float &rightSum) const {
        leftSum = 0.0f; rightSum = 0.0f;
        const float rad = forwardAngleDeg * PI_F / 180.0f;
        const float ux = cosf(rad), uz = sinf(rad);
        const float radiusSq = radius * radius;
        const int minGx = std::max(0, (int)floor((x - radius - originX) / cellSize));
        const int maxGx = std::min(width - 1, (int)floor((x + radius - originX) / cellSize));
        const int minGz = std::max(0, (int)floor((z - radius - originZ) / cellSize));
        const int maxGz = std::min(height - 1, (int)floor((z + radius - originZ) / cellSize));
        for (int gz = minGz; gz <= maxGz; gz++) {
            const float cz = originZ + (gz + 0.5f) * cellSize;
            const float dz = cz - z;
            for (int gx = minGx; gx <= maxGx; gx++) {
                const float cx = originX + (gx + 0.5f) * cellSize;
                const float dx = cx - x;
                const float distSq = dx * dx + dz * dz;
                if (distSq > radiusSq || distSq <= 1e-6f) continue;
                const float proj = ux * dx + uz * dz;
                if (proj <= 0.0f) continue;
                const float leftComp = uz * dx - ux * dz;
                const float absLeft = fabsf(leftComp);
                if (absLeft >= proj * tanMin && absLeft <= proj * tanMax) {
                    const float c = map[gz * width + gx];
                    if (leftComp > 0.0f) leftSum += c;
                    else if (leftComp < 0.0f) rightSum += c;
                }
            }
        }
    }
    void deposit(float x, float z, float amount, double &total) {
        int gx = 0, gz = 0;
        if (worldToCell(x, z, gx, gz)) { cells[gz * width + gx] += amount; total += amount; }
    }
    void evaporate(float dt, float halfLifeSec) {
        const float decay = powf(2.0f, -dt / halfLifeSec);
        for (auto &c : cells) c *= decay;
    }
};

struct Ant {
    int id;
    float x, y, z;      // pos
    float ox, oy, oz;   // opos (start of step)
    float vy = 0.0f;
    float forwardAngle;
    bool backToNest = false;
};

static float wrapDeg(float a) { while (a > 180.f) a -= 360.f; while (a < -180.f) a += 360.f; return a; }

static bool parseFiniteFloat(const char *text, float &value) {
    char *end = nullptr;
    errno = 0;
    const float parsed = std::strtof(text, &end);
    if (errno == ERANGE || end == text || *end != '\0' || !std::isfinite(parsed)) return false;
    value = parsed;
    return true;
}

int main(int argc, char **argv) {
    if (argc < 7 || argc > 11) {
        fprintf(stderr, "usage: headless_arena SEED CONTACTS EVAP VARIANT MINUTES OUTPREFIX [GAIN_A [P_ENTRY [SIGMA1 [SIGMA2]]]]\n");
        return 1;
    }
    const int seed = atoi(argv[1]);
    const bool contacts = atoi(argv[2]) != 0;
    const bool evap = atoi(argv[3]) != 0;
    const int variant = atoi(argv[4]);
    const double minutes = atof(argv[5]);
    const std::string out = argv[6];
    float gainA = PHEROMONE_TURN_GAIN;
    float pEntry = OPEN_ARENA_ENTRY_PROB_PER_01S;
    float sigma1 = PHEROMONE_SIGMA1;
    float sigma2 = PHEROMONE_SIGMA2;
    const char *parameterNames[] = {"GAIN_A", "P_ENTRY", "SIGMA1", "SIGMA2"};
    float *parameters[] = {&gainA, &pEntry, &sigma1, &sigma2};
    for (int i = 0; i < 4 && i + 7 < argc; i++) {
        if (!parseFiniteFloat(argv[i + 7], *parameters[i])) {
            fprintf(stderr, "invalid %s: %s\n", parameterNames[i], argv[i + 7]);
            return 2;
        }
    }
    if (gainA < 0.0f || pEntry < 0.0f || pEntry > 1.0f || sigma1 < 0.0f || sigma2 < 0.0f) {
        fprintf(stderr, "GAIN_A, SIGMA1 and SIGMA2 must be non-negative; P_ENTRY must be in [0, 1]\n");
        return 2;
    }
    const long totalSteps = (long)llround(minutes * 60.0 / timestep);

    std::mt19937 rng(seed);
    PheromoneGrid grid; grid.clear();
    std::vector<Ant> ants;
    int inNest = OPEN_ARENA_COLONY_SIZE, returned = 0, nextId = 0;
    long step = 0;
    double totalDeposited = 0.0;

    // ---- outputs ----
    FILE *fOcc = fopen((out + "_occ.csv").c_str(), "w");
    fprintf(fOcc, "t_s,in_arena,near_border,in_nest,returned,pher_total,deposited_total,gain_A_deg,p_entry_per_0.1s,sigma1,sigma2_deg\n");
    FILE *fTurn = fopen((out + "_turns.bin").c_str(), "wb");  // float: t, alpha_meas, Lm, Rm, dist_border
    FILE *fSense = fopen((out + "_sense.csv").c_str(), "w");   // per minute: turn events, zero, <50, mean L+R
    fprintf(fSense, "minute,turn_events,zero_LR,LR_below_50,LR_below_500,median_LR\n");
    // Trail images: 300 snapshots 1 s apart, 2 mm bins (500x500)
    const int IMG = 500;
    const double winStart[] = {0, 5, 10, 25, 55};
    const int nWin = 5;
    std::vector<std::vector<uint16_t>> img(nWin, std::vector<uint16_t>(IMG * IMG, 0));

    // Tracking for the turning-response analysis (Perna et al. protocol)
    // Windows every 0.8 s: positions at t0, t0+0.4, t0+0.8. Map at t0+0.4-16 s.
    const int RING = 21;
    std::vector<std::vector<float>> mapRing(RING);  // snapshots at t = k*0.8+0.4
    struct Track { float x0, z0, x1, z1; bool has0 = false, has1 = false; };
    std::vector<Track> track;  // indexed by ant id
    track.resize(200000);
    std::vector<float> senseLR;  // per-minute L+R of model turn events
    long tEvents = 0, tZero = 0, tB50 = 0, tB500 = 0;

    // spatial grid for contacts
    const int NB = (int)ceil(2 * OPEN_ARENA_RADIUS / BUCKET_WIDTH) + 2;
    std::vector<int> cellStart(NB * NB + 1), cellCount(NB * NB), sorted;

    std::uniform_real_distribution<double> u01(0.0, 1.0);
    std::uniform_real_distribution<float> uAngle(0.0f, 360.0f);
    std::uniform_real_distribution<float> uSpawnRadius(0.0f, OPEN_ARENA_NEST_RADIUS); // 2 cm nest disk (120 units) to reduce spawn overlap
    std::normal_distribution<float> eps1Dist(0.0f, sigma1 > 0.0f ? sigma1 : 1.0f);
    std::normal_distribution<float> eps2Dist(0.0f, sigma2 > 0.0f ? sigma2 : 1.0f);

    const int turnIntervalSteps = (int)lround(PHEROMONE_TURN_INTERVAL / timestep);  // 40
    const int entryIntervalSteps = (int)lround(0.1f / timestep);                    // 10

    for (long it = 0; it < totalSteps; it++) {
        const double tNow = step * (double)timestep;
        // ---------- measurement hooks at the start of the step (before movement) ----------
        if (step % 40 == 0) {
            // tracking windows (every 0.8 s = 80 steps; phase 0 -> t0/t2, phase 40 -> t1)
            if (step % 80 == 0) {
                const int k1 = (int)((step - 40) / 80);  // window whose t1 was 40 steps ago
                for (auto &a : ants) {
                    Track &tr = track[a.id];
                    if (tr.has0 && tr.has1 && k1 >= 20) {
                        const float d1x = tr.x1 - tr.x0, d1z = tr.z1 - tr.z0;
                        const float d2x = a.x - tr.x1, d2z = a.z - tr.z1;
                        const float l1 = sqrtf(d1x * d1x + d1z * d1z), l2 = sqrtf(d2x * d2x + d2z * d2z);
                        const float rB = OPEN_ARENA_RADIUS - sqrtf(tr.x1 * tr.x1 + tr.z1 * tr.z1);
                        if (l1 >= 24.0f && l2 >= 24.0f) {  // 0.4 cm
                            float h1 = atan2f(d1z, d1x) * 180.f / PI_F, h2 = atan2f(d2z, d2x) * 180.f / PI_F;
                            // In simulator coordinates a left turn (positive alpha) decreases forwardAngle.
                            float alpha = -wrapDeg(h2 - h1);
                            const std::vector<float> &m = mapRing[(k1 - 20) % RING];
                            float Lm, Rm;
                            // 90 deg front quadrants, radius 1 cm: tan(0)..tan(90)
                            grid.senseGeneric(m.data(), tr.x1, tr.z1, h1, 60.0f, 0.0f, 1e9f, Lm, Rm);
                            float rec[5] = {(float)tNow, alpha, Lm, Rm, rB};
                            fwrite(rec, sizeof(float), 5, fTurn);
                        }
                    }
                    tr.x0 = a.x; tr.z0 = a.z; tr.has0 = true; tr.has1 = false;
                }
            } else {
                const int k = (int)((step - 40) / 80);
                mapRing[k % RING] = grid.cells;  // map at t = k*0.8+0.4
                for (auto &a : ants) {
                    Track &tr = track[a.id];
                    if (tr.has0) { tr.x1 = a.x; tr.z1 = a.z; tr.has1 = true; }
                }
            }
        }
        if (step % 100 == 0) {  // 1 s snapshots
            int nb = 0;
            for (auto &a : ants) if (OPEN_ARENA_RADIUS - sqrtf(a.x * a.x + a.z * a.z) < 150.0f) nb++;
            double pt = 0; for (float c : grid.cells) pt += c;
            fprintf(fOcc, "%.0f,%d,%d,%d,%d,%.4f,%.4f,%.4f,%.8g,%.4f,%.4f\n",
                    tNow, (int)ants.size(), nb, inNest, returned, pt, totalDeposited,
                    gainA, pEntry, sigma1, sigma2);
            for (int w = 0; w < nWin; w++) {
                if (tNow >= winStart[w] * 60 && tNow < winStart[w] * 60 + 300) {
                    for (auto &a : ants) {
                        int ix = (int)((a.x + OPEN_ARENA_RADIUS) / 12.0f), iz = (int)((a.z + OPEN_ARENA_RADIUS) / 12.0f);
                        if (ix >= 0 && ix < IMG && iz >= 0 && iz < IMG) img[w][iz * IMG + ix]++;
                    }
                }
            }
        }
        if (step % 6000 == 0 && step > 0) {
            std::sort(senseLR.begin(), senseLR.end());
            float med = senseLR.empty() ? 0.f : senseLR[senseLR.size() / 2];
            fprintf(fSense, "%ld,%ld,%ld,%ld,%ld,%.3f\n", step / 6000, tEvents, tZero, tB50, tB500, med);
            senseLR.clear(); tEvents = tZero = tB50 = tB500 = 0;
        }

        // ---------- scheduling (antsim.cpp, main loop) ----------
        const bool turnStep = (step % turnIntervalSteps == 0);
        if (step % entryIntervalSteps == 0) {
            int waiting = inNest;
            for (int i = 0; i < waiting; i++) {
                if (u01(rng) < pEntry) {
                    inNest--;
                    float spawnAngle = uAngle(rng) * PI_F / 180.0f;
                    float spawnR = uSpawnRadius(rng);
                    Ant a; a.id = nextId++;
                    a.x = cosf(spawnAngle) * spawnR; a.y = RADIUS / 2.0f; a.z = sinf(spawnAngle) * spawnR;
                    a.ox = a.x; a.oy = a.y; a.oz = a.z;
                    a.forwardAngle = spawnAngle * 180.0f / PI_F;
                    ants.push_back(a);
                }
            }
            for (auto &a : ants)
                if (!a.backToNest && u01(rng) < OPEN_ARENA_RETURN_RATE_PER_01S) a.backToNest = true;
        }
        step++;

        // ---------- applyForces + predictPosition ----------
        for (auto &a : ants) {
            a.ox = a.x; a.oy = a.y; a.oz = a.z;
            bool headingToNest = false;
            float nestAngle = atan2f(-a.z, -a.x) * 180.0f / PI_F;
            if (a.backToNest) {
                float d2 = a.x * a.x + a.z * a.z;
                if (d2 <= OPEN_ARENA_NEST_RADIUS * OPEN_ARENA_NEST_RADIUS && d2 > 0.0001f) { a.forwardAngle = nestAngle; headingToNest = true; }
            }
            if (!headingToNest && turnStep && a.y <= RADIUS + 1.0f) {
                float L = 0, R = 0;
                grid.sense(a.x, a.z, a.forwardAngle, L, R);
                float tot = L + R;
                tEvents++; senseLR.push_back(tot);
                if (tot <= 0) tZero++;
                if (tot < 50) tB50++;
                if (tot < 500) tB500++;
                if (variant == 0) {
                    if (tot > 0.0f) {
                        float e1 = sigma1 > 0.0f ? eps1Dist(rng) : 0.0f;
                        float e2 = sigma2 > 0.0f ? eps2Dist(rng) : 0.0f;
                        float alphaDeg = gainA * ((L - R + e1) / tot) + e2;
                        a.forwardAngle -= alphaDeg;
                    } else {
                        a.forwardAngle = uAngle(rng);
                    }
                } else {
                    float e2 = sigma2 > 0.0f ? eps2Dist(rng) : 0.0f;
                    float alphaDeg = gainA * ((L - R) / (tot + T0_VARIANT)) + e2;
                    a.forwardAngle -= alphaDeg;
                }
            }
            const float speed = 120.0f;
            float rad = a.forwardAngle * PI_F / 180.0f;
            float vx = cosf(rad) * speed, vz = sinf(rad) * speed;
            a.vy = a.vy - 1.0f * gravity * timestep;
            a.x += vx * timestep; a.y += a.vy * timestep; a.z += vz * timestep;
        }

        // ---------- spatial hashing (built once per step from predicted positions) ----------
        const int n = (int)ants.size();
        std::vector<int> cellOf(n);
        if (contacts) {
            std::fill(cellCount.begin(), cellCount.end(), 0);
            for (int i = 0; i < n; i++) {
                int bx = std::min(NB - 1, std::max(0, (int)floor((ants[i].x + OPEN_ARENA_RADIUS) / BUCKET_WIDTH) + 1));
                int bz = std::min(NB - 1, std::max(0, (int)floor((ants[i].z + OPEN_ARENA_RADIUS) / BUCKET_WIDTH) + 1));
                cellOf[i] = bz * NB + bx; cellCount[cellOf[i]]++;
            }
            cellStart[0] = 0;
            for (int c = 0; c < NB * NB; c++) cellStart[c + 1] = cellStart[c] + cellCount[c];
            sorted.assign(n, 0);
            std::vector<int> fill(cellStart.begin(), cellStart.end() - 1);
            for (int i = 0; i < n; i++) sorted[fill[cellOf[i]]++] = i;
        }

        // ---------- solver iterations ----------
        for (int iter = 0; iter < solverIter; iter++) {
            for (int i = 0; i < n; i++) {
                Ant &p = ants[i];
                if (contacts) {
                    int c = cellOf[i]; int bx = c % NB, bz = c / NB;
                    for (int dzc = -1; dzc <= 1; dzc++) for (int dxc = -1; dxc <= 1; dxc++) {
                        int cx = bx + dxc, cz = bz + dzc;
                        if (cx < 0 || cz < 0 || cx >= NB || cz >= NB) continue;
                        int cc = cz * NB + cx;
                        for (int s = cellStart[cc]; s < cellStart[cc + 1]; s++) {
                            int j = sorted[s]; if (j == i) continue;
                            Ant &q = ants[j];
                            double dX = p.x - q.x, dY = p.y - q.y, dZ = p.z - q.z;
                            double d = sqrt(dX * dX + dY * dY + dZ * dZ);
                            double cd = d - 2 * RADIUS;
                            if (cd < 0 && d > 0.0001) {
                                double nx = dX / d, ny = dY / d, nz = dZ / d;
                                p.x -= nx * cd * 0.5; p.y -= ny * cd * 0.5; p.z -= nz * cd * 0.5;
                                q.x += nx * cd * 0.5; q.y += ny * cd * 0.5; q.z += nz * cd * 0.5;
                                // friction (Vector3Perpendicular of a horizontal normal = (-nz,0,nx))
                                float ndx = (p.x - p.ox) - (q.x - q.ox), ndy = (p.y - p.oy) - (q.y - q.oy), ndz = (p.z - p.oz) - (q.z - q.oz);
                                float mx = p.x - q.x, my = p.y - q.y, mz = p.z - q.z;
                                float ml = sqrtf(mx * mx + my * my + mz * mz); if (ml <= 0) continue;
                                mx /= ml; my /= ml; mz /= ml;
                                // raylib Vector3Perpendicular
                                float ax = fabsf(mx), ay = fabsf(my), az = fabsf(mz);
                                float cxv = 1, cyv = 0, czv = 0, mn = ax;
                                if (ay < mn) { mn = ay; cxv = 0; cyv = 1; czv = 0; }
                                if (az < mn) { cxv = 0; cyv = 0; czv = 1; }
                                float px = my * czv - mz * cyv, py = mz * cxv - mx * czv, pz = mx * cyv - my * cxv;
                                float dot = ndx * px + ndy * py + ndz * pz;
                                float tx = px * dot, ty = py * dot, tz = pz * dot;
                                float ts = sqrtf(tx * tx + ty * ty + tz * tz);
                                if (ts == 0 || std::isnan(tx)) continue;
                                p.x += -tx * particleFriction; p.y += -ty * particleFriction; p.z += -tz * particleFriction;
                                q.x -= -tx * particleFriction; q.y -= -ty * particleFriction; q.z -= -tz * particleFriction;
                            }
                        }
                    }
                }
                // keepInWalls (scene 7)
                if (p.y - RADIUS / 2 < 0.0f) p.y = RADIUS / 2;
                float eff = OPEN_ARENA_RADIUS - RADIUS;
                float dxz = sqrtf(p.x * p.x + p.z * p.z);
                if (dxz > eff && dxz > 0.0001f) {
                    float nx = p.x / dxz, nz = p.z / dxz;
                    p.x = nx * eff; p.z = nz * eff;
                    float rad = p.forwardAngle * PI_F / 180.0f;
                    float ux = cosf(rad), uz = sinf(rad);
                    if (ux * nx + uz * nz > 0.0f) {
                        float dot1 = ux * (-nz) + uz * nx;
                        float tx = (dot1 >= 0.0f) ? -nz : nz;
                        float tz = (dot1 >= 0.0f) ? nx : -nx;
                        p.forwardAngle = atan2f(tz, tx) * 180.0f / PI_F;
                    }
                }
            }
        }
        // Retain geometric contact corrections, but do not turn upward depenetration
        // into a ballistic rebound in this arena, which has no upward locomotion.
        for (auto &a : ants) {
            a.vy = std::max(-1000.0f, std::min(1000.0f, (a.y - a.oy) / timestep * 0.999f));
            if (a.vy > 0.0f) a.vy = 0.0f;
        }

        // ---------- returns ----------
        for (int i = (int)ants.size() - 1; i >= 0; i--) {
            if (ants[i].backToNest) {
                float d2 = ants[i].x * ants[i].x + ants[i].z * ants[i].z;
                if (d2 <= OPEN_ARENA_NEST_RADIUS * OPEN_ARENA_NEST_RADIUS) {
                    track[ants[i].id].has0 = false; track[ants[i].id].has1 = false;
                    ants[i] = ants.back(); ants.pop_back();
                    returned++; inNest++;
                }
            }
        }
        // ---------- deposition + evaporation ----------
        for (auto &a : ants) if (a.y <= RADIUS + 1.0f) grid.deposit(a.x, a.z, PHEROMONE_DEPOSITION_RATE * timestep, totalDeposited);
        if (evap) grid.evaporate(timestep, PHEROMONE_HALF_LIFE_SEC);
    }
    fclose(fOcc); fclose(fTurn); fclose(fSense);
    for (int w = 0; w < nWin; w++) {
        FILE *f = fopen((out + "_img" + std::to_string((int)winStart[w]) + ".u16").c_str(), "wb");
        fwrite(img[w].data(), 2, IMG * IMG, f); fclose(f);
    }
    // downsampled final pheromone map (2 mm)
    std::vector<float> ph(IMG * IMG, 0);
    for (int gz = 0; gz < PHEROMONE_GRID_RES; gz++) for (int gx = 0; gx < PHEROMONE_GRID_RES; gx++)
        ph[(gz / 2) * IMG + gx / 2] += grid.cells[gz * PHEROMONE_GRID_RES + gx];
    FILE *f = fopen((out + "_pher.f32").c_str(), "wb"); fwrite(ph.data(), 4, IMG * IMG, f); fclose(f);
    return 0;
}
