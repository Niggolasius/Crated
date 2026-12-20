// Crated – Prototyp
// Grosser Raum voller Kisten, zerstoerbar per Nahkampf (Hammer) und Fernkampf
// (Blaster). Silber und Gold springen heraus und werden magnetisch eingesammelt.
// Zwei Kistenmodi (TAB): "fest" (Kisten fallen nur senkrecht nach, R&C-PS2-artig)
// und "Physik" (Rigid Bodies, anrempeln, umkippen, purzeln).

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>

#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdarg>
#include <ctime>
#include <thread>
#include <string>
#include <vector>

// ---------------------------------------------------------------------------
// Konstanten
// ---------------------------------------------------------------------------
static const float KISTE_H = 0.86f;      // Hoehe der Kiste (Mesh: y 0..0.86)
static const float KISTE_HALB = 0.5f;    // halbe Breite des Colliders
static const float KISTE_RASTER = 1.04f; // Abstand im Stapel (Eckbeschlaege ragen ueber)
static const float RAUM_X = 24.0f;       // Raum: x -24..24
static const float RAUM_Z = 18.0f;       //       z -18..18
static const float WAND_H = 6.0f;
static const float GRAVITATION = -18.0f;

// ---------------------------------------------------------------------------
// Jolt: Layer-Setup (wie im offiziellen HelloWorld)
// ---------------------------------------------------------------------------
namespace Layers {
static constexpr JPH::ObjectLayer STATISCH = 0;
static constexpr JPH::ObjectLayer BEWEGLICH = 1;
static constexpr JPH::ObjectLayer ANZAHL = 2;
}  // namespace Layers

namespace BPLayers {
static constexpr JPH::BroadPhaseLayer STATISCH(0);
static constexpr JPH::BroadPhaseLayer BEWEGLICH(1);
static constexpr JPH::uint ANZAHL = 2;
}  // namespace BPLayers

class BPLayerInterface final : public JPH::BroadPhaseLayerInterface {
public:
    JPH::uint GetNumBroadPhaseLayers() const override { return BPLayers::ANZAHL; }
    JPH::BroadPhaseLayer GetBroadPhaseLayer(JPH::ObjectLayer l) const override {
        return l == Layers::STATISCH ? BPLayers::STATISCH : BPLayers::BEWEGLICH;
    }
#if defined(JPH_EXTERNAL_PROFILE) || defined(JPH_PROFILE_ENABLED)
    const char *GetBroadPhaseLayerName(JPH::BroadPhaseLayer) const override { return "layer"; }
#endif
};

class ObjVsBPFilter final : public JPH::ObjectVsBroadPhaseLayerFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::BroadPhaseLayer b) const override {
        return a == Layers::STATISCH ? b == BPLayers::BEWEGLICH : true;
    }
};

class ObjPairFilter final : public JPH::ObjectLayerPairFilter {
public:
    bool ShouldCollide(JPH::ObjectLayer a, JPH::ObjectLayer b) const override {
        return a == Layers::STATISCH ? b == Layers::BEWEGLICH : true;
    }
};

static JPH::Vec3 J(Vector3 v) { return JPH::Vec3(v.x, v.y, v.z); }
static Vector3 R(JPH::Vec3 v) { return {v.GetX(), v.GetY(), v.GetZ()}; }

static float Zufall(float a, float b) { return a + (b - a) * (float)rand() / (float)RAND_MAX; }

// ---------------------------------------------------------------------------
// Rendering: Modelle, Shader, Instancing
// ---------------------------------------------------------------------------
static const char *VS_INSTANZ = R"(#version 330
in vec3 vertexPosition; in vec2 vertexTexCoord; in vec3 vertexNormal;
in mat4 instanceTransform;
uniform mat4 mvp;
out vec3 fragPosition; out vec2 fragTexCoord; out vec3 fragNormal;
void main() {
    vec4 w = instanceTransform * vec4(vertexPosition, 1.0);
    fragPosition = w.xyz;
    fragTexCoord = vertexTexCoord;
    fragNormal = mat3(instanceTransform) * vertexNormal;
    gl_Position = mvp * w;
})";

static const char *VS_EINZELN = R"(#version 330
in vec3 vertexPosition; in vec2 vertexTexCoord; in vec3 vertexNormal;
uniform mat4 mvp; uniform mat4 matModel;
out vec3 fragPosition; out vec2 fragTexCoord; out vec3 fragNormal;
void main() {
    fragPosition = (matModel * vec4(vertexPosition, 1.0)).xyz;
    fragTexCoord = vertexTexCoord;
    fragNormal = mat3(matModel) * vertexNormal;
    gl_Position = mvp * vec4(vertexPosition, 1.0);
})";

static const char *FS_LICHT = R"(#version 330
in vec3 fragPosition; in vec2 fragTexCoord; in vec3 fragNormal;
uniform sampler2D texture0; uniform vec4 colDiffuse;
uniform vec3 sonnenRichtung; uniform vec3 kameraPos; uniform float leuchten;
out vec4 finalColor;
void main() {
    vec4 tex = texture(texture0, fragTexCoord) * colDiffuse;
    vec3 n = normalize(fragNormal);
    float diffus = max(dot(n, -sonnenRichtung), 0.0);
    vec3 himmel = vec3(0.55, 0.62, 0.85), boden = vec3(0.32, 0.26, 0.40);
    vec3 umgebung = mix(boden, himmel, n.y * 0.5 + 0.5);
    vec3 licht = umgebung * 0.80 + vec3(1.0, 0.86, 0.68) * diffus * 0.75;
    vec3 farbe = mix(tex.rgb * licht, tex.rgb * 1.2, leuchten);
    float d = length(kameraPos - fragPosition);
    float nebel = clamp((d - 28.0) / 70.0, 0.0, 0.55);
    farbe = mix(farbe, vec3(0.20, 0.25, 0.42), nebel);
    finalColor = vec4(farbe, tex.a);
})";

struct Modell {
    Model model{};
    Mesh *mesh = nullptr;
    Material matInstanz{};
    Material matEinzeln{};
    std::vector<Matrix> instanzen;
};

struct Grafik {
    Shader instanz{}, einzeln{};
    int locSonneI = -1, locKameraI = -1, locLeuchtenI = -1;
    int locSonneE = -1, locKameraE = -1, locLeuchtenE = -1;
};
static Grafik G;

static void ModellLaden(Modell &m, const char *pfad) {
    m.model = LoadModel(pfad);
    if (m.model.meshCount < 1) {
        TraceLog(LOG_ERROR, "Modell %s ohne Mesh", pfad);
        return;
    }
    m.mesh = &m.model.meshes[0];
    Material quelle = m.model.materials[m.model.meshMaterial[0]];
    Texture2D &tex = quelle.maps[MATERIAL_MAP_DIFFUSE].texture;
    GenTextureMipmaps(&tex);
    SetTextureFilter(tex, TEXTURE_FILTER_TRILINEAR);
    m.matInstanz = LoadMaterialDefault();
    m.matInstanz.shader = G.instanz;
    m.matInstanz.maps[MATERIAL_MAP_DIFFUSE].texture = tex;
    m.matEinzeln = LoadMaterialDefault();
    m.matEinzeln.shader = G.einzeln;
    m.matEinzeln.maps[MATERIAL_MAP_DIFFUSE].texture = tex;
}

static void LeuchtenSetzen(float wert) {
    SetShaderValue(G.instanz, G.locLeuchtenI, &wert, SHADER_UNIFORM_FLOAT);
    SetShaderValue(G.einzeln, G.locLeuchtenE, &wert, SHADER_UNIFORM_FLOAT);
}

static void InstanzenZeichnen(Modell &m, float leuchten = 0.0f) {
    if (m.instanzen.empty() || !m.mesh) return;
    LeuchtenSetzen(leuchten);
    // raylib zeichnet Instanzen in einem Draw-Call; grosse Mengen in Bloecken
    const size_t BLOCK = 4096;
    for (size_t i = 0; i < m.instanzen.size(); i += BLOCK) {
        int n = (int)std::min(BLOCK, m.instanzen.size() - i);
        DrawMeshInstanced(*m.mesh, m.matInstanz, m.instanzen.data() + i, n);
    }
    m.instanzen.clear();
}

static void EinzelnZeichnen(Modell &m, Matrix transform, float leuchten = 0.0f) {
    if (!m.mesh) return;
    LeuchtenSetzen(leuchten);
    DrawMesh(*m.mesh, m.matEinzeln, transform);
}

// Transform: erst Offset im Modell, dann Rotation, Skalierung, dann Position
static Matrix Trafo(Vector3 pos, Quaternion rot, float skala = 1.0f,
                        Vector3 offset = {0, 0, 0}) {
    Matrix m = MatrixTranslate(offset.x, offset.y, offset.z);
    m = MatrixMultiply(m, MatrixScale(skala, skala, skala));
    m = MatrixMultiply(m, QuaternionToMatrix(rot));
    m = MatrixMultiply(m, MatrixTranslate(pos.x, pos.y, pos.z));
    return m;
}

// ---------------------------------------------------------------------------
// Audio: kleine synthetische Sounds (keine Dateien noetig)
// ---------------------------------------------------------------------------
struct SoundPool {
    Sound basis{};
    std::vector<Sound> aliase;
    int naechster = 0;
    void Spielen(float pitch = 1.0f, float lautstaerke = 1.0f) {
        if (aliase.empty()) return;
        Sound &s = aliase[naechster];
        naechster = (naechster + 1) % (int)aliase.size();
        SetSoundPitch(s, pitch);
        SetSoundVolume(s, lautstaerke);
        PlaySound(s);
    }
};

template <typename F>
static SoundPool SoundErzeugen(float dauer, F generator, int stimmen = 8) {
    if (!IsAudioDeviceReady()) return SoundPool{};   // ohne Audiogeraet stumm weiterspielen
    const int rate = 44100;
    int n = (int)(dauer * rate);
    short *daten = (short *)MemAlloc(n * sizeof(short));
    for (int i = 0; i < n; i++) {
        float t = (float)i / rate;
        float v = generator(t, t / dauer);
        daten[i] = (short)(Clamp(v, -1.0f, 1.0f) * 32000.0f);
    }
    Wave w{(unsigned int)n, (unsigned int)rate, 16, 1, daten};
    SoundPool p;
    p.basis = LoadSoundFromWave(w);
    UnloadWave(w);
    for (int i = 0; i < stimmen; i++) p.aliase.push_back(LoadSoundAlias(p.basis));
    return p;
}

// ---------------------------------------------------------------------------
// Spielobjekte
// ---------------------------------------------------------------------------
enum class Modus { FEST, PHYSIK };

struct Kiste {
    Vector3 pos;          // Mittelpunkt
    Quaternion rot;
    Vector3 vorPos;       // Stand beim vorigen Physikschritt (Interpolation)
    Quaternion vorRot;
    float gierung;        // Yaw (fester Modus)
    int saeule = -1;      // Stapel-Spalte (fester Modus)
    bool aktiv = true;
    bool faellt = false;
    float vy = 0.0f;
    float stauchen = 0.0f;  // Landungs-Squash (Gamefeel)
    JPH::BodyID body;
};

struct Truemmer {
    int typ;
    Vector3 pos, vel;
    Quaternion rot;
    Vector3 achse;
    float drehung, leben, maxLeben;
};

struct Pickup {
    bool gold;
    Vector3 pos, vel;
    float alter = 0.0f;
    float drehung = 0.0f;
    bool magnet = false;
    float sog = 0.0f;
};

struct Projektil {
    Vector3 pos, dir;
    float leben;
};

struct Blitz {   // kurzer Aufprall-/Zerbrech-Effekt
    Vector3 pos;
    float t, dauer, groesse;
    Color farbe;
};

// ---------------------------------------------------------------------------
// Spielzustand
// ---------------------------------------------------------------------------
struct Spiel {
    // Physik
    JPH::TempAllocatorImpl *temp = nullptr;
    JPH::JobSystemThreadPool *jobs = nullptr;
    BPLayerInterface bpInterface;
    ObjVsBPFilter objVsBp;
    ObjPairFilter objPair;
    JPH::PhysicsSystem physik;
    JPH::Ref<JPH::CharacterVirtual> figur;
    JPH::RefConst<JPH::Shape> kistenForm;

    Modus modus = Modus::FEST;
    std::vector<Kiste> kisten;
    std::vector<std::vector<int>> saeulen;  // je Spalte: Kisten von unten nach oben
    std::vector<Truemmer> truemmer;
    std::vector<Pickup> pickups;
    std::vector<Projektil> projektile;
    std::vector<Blitz> blitze;

    // Spieler
    float blickGier = 0.0f;   // Kamera-Yaw
    float blickNick = 0.35f;  // Kamera-Pitch
    float figurGier = 0.0f;   // Blickrichtung der Figur
    float hammerT = -1.0f;    // >=0: Schlag laeuft
    bool hammerTraf = false;
    float schussCooldown = 0.0f;
    float rueckstoss = 0.0f;

    // Wertung / UI
    int silber = 0, gold = 0;
    float silberPop = 0.0f, goldPop = 0.0f;
    int combo = 0;
    float comboTimer = 0.0f;
    int kistenZerstoert = 0;
    float kameraWackeln = 0.0f;
    // Statistik (Autotest)
    int schlaege = 0, schlaegeTreffer = 0, schuesse = 0, schuesseTreffer = 0;
    int pickupsGespawnt = 0, pickupsGesammelt = 0;
    float zielhilfe = -1.0f;  // Distanz der Zielhilfe-Kiste beim letzten Schlag (-1 = keine)
    float hitstop = 0.0f;     // kurzer Stillstand beim Treffer (Wucht)
    float alpha = 1.0f;       // Interpolation zwischen Physikschritten

    // Sounds
    SoundPool sPling, sKnacks, sSchuss, sSchwung;
};

static Spiel S;

struct Diagnose {
    FILE *log = nullptr;
    bool overlay = false;
    float verlauf[240] = {};
    int pos = 0;
    double logikMs = 0, physikMs = 0, zeichnenMs = 0;
    int zerstoertImFrame = 0;
    int spitzen = 0;
    std::vector<float> alle;   // Frame-Zeiten fuer die Statistik am Ende
};
static Diagnose D;
static void LogZeile(const char *fmt, ...);
static const char *quelle = "?";   // wer hat die Kiste zerstoert (fuers Log)

// Modelle
static Modell M_KISTE, M_BODEN, M_BODEN_WARN, M_WAND, M_SAEULE, M_FIGUR, M_HAMMER,
    M_BLASTER, M_PROJEKTIL, M_SILBER, M_GOLD;
static Modell M_TRUEMMER[6];
enum { T_PLANKE_LANG, T_PLANKE_KURZ, T_LEISTE, T_DECKEL, T_ECKWINKEL, T_SPLITTER };

// ---------------------------------------------------------------------------
// Physik-Hilfen
// ---------------------------------------------------------------------------
static void StatischeBox(Vector3 mitte, Vector3 halb) {
    JPH::BodyInterface &bi = S.physik.GetBodyInterface();
    JPH::BodyCreationSettings bcs(new JPH::BoxShape(J(halb)), JPH::RVec3(mitte.x, mitte.y, mitte.z),
                                  JPH::Quat::sIdentity(), JPH::EMotionType::Static,
                                  Layers::STATISCH);
    bcs.mFriction = 0.8f;
    bi.CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
}

static void KisteHinzufuegen(Vector3 boden, float gierung, int saeule) {
    Kiste k;
    k.pos = {boden.x, boden.y + KISTE_H * 0.5f, boden.z};
    k.gierung = gierung;
    k.rot = QuaternionFromAxisAngle({0, 1, 0}, gierung);
    k.vorPos = k.pos;
    k.vorRot = k.rot;
    k.saeule = saeule;

    JPH::BodyInterface &bi = S.physik.GetBodyInterface();
    bool physik = S.modus == Modus::PHYSIK;
    JPH::BodyCreationSettings bcs(S.kistenForm, JPH::RVec3(k.pos.x, k.pos.y, k.pos.z),
                                  JPH::Quat(k.rot.x, k.rot.y, k.rot.z, k.rot.w),
                                  physik ? JPH::EMotionType::Dynamic : JPH::EMotionType::Kinematic,
                                  Layers::BEWEGLICH);
    bcs.mFriction = 0.7f;
    bcs.mRestitution = 0.05f;
    bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    bcs.mMassPropertiesOverride.mMass = 20.0f;
    bcs.mUserData = (JPH::uint64)(S.kisten.size() + 1);
    k.body = bi.CreateAndAddBody(bcs, JPH::EActivation::DontActivate);  // ruhend starten
    if (saeule >= 0) S.saeulen[saeule].push_back((int)S.kisten.size());
    S.kisten.push_back(k);
}

static int NeueSaeule() {
    S.saeulen.emplace_back();
    return (int)S.saeulen.size() - 1;
}

// Block aus Kisten: nx * nz Spalten, ny hoch. luecken: Wahrscheinlichkeit fuer
// fehlende obere Kisten (lockerer Look).
static void KistenBlock(Vector3 ecke, int nx, int ny, int nz, float drehung = 0.0f,
                        float zackig = 0.0f) {
    for (int ix = 0; ix < nx; ix++)
        for (int iz = 0; iz < nz; iz++) {
            int s = NeueSaeule();
            int hoehe = ny;
            if (zackig > 0.0f && Zufall(0, 1) < zackig) hoehe = std::max(1, ny - 1 - rand() % 2);
            Vector3 p = {ecke.x + ix * KISTE_RASTER, 0.0f, ecke.z + iz * KISTE_RASTER};
            // um Blockmitte drehen
            Vector3 mitte = {ecke.x + (nx - 1) * KISTE_RASTER * 0.5f, 0, ecke.z + (nz - 1) * KISTE_RASTER * 0.5f};
            Vector3 rel = Vector3RotateByAxisAngle(Vector3Subtract(p, mitte), {0, 1, 0}, drehung);
            p = Vector3Add(mitte, rel);
            for (int iy = 0; iy < hoehe; iy++)
                KisteHinzufuegen({p.x, iy * KISTE_H, p.z}, drehung, s);
        }
}

// Pyramide (Treppenstapel) in x-Richtung
static void KistenPyramide(Vector3 start, int basis, int tiefe) {
    for (int ix = 0; ix < basis; ix++)
        for (int iz = 0; iz < tiefe; iz++) {
            int s = NeueSaeule();
            int hoehe = std::min(ix + 1, basis - ix);
            for (int iy = 0; iy < hoehe; iy++)
                KisteHinzufuegen({start.x + ix * KISTE_RASTER, iy * KISTE_H, start.z + iz * KISTE_RASTER},
                                 0.0f, s);
        }
}

static void KistenEntfernenAlle() {
    JPH::BodyInterface &bi = S.physik.GetBodyInterface();
    for (Kiste &k : S.kisten)
        if (k.aktiv) {
            bi.RemoveBody(k.body);
            bi.DestroyBody(k.body);
        }
    S.kisten.clear();
    S.saeulen.clear();
}

static void LevelAufbauen() {
    KistenEntfernenAlle();
    S.truemmer.clear();
    S.pickups.clear();
    S.projektile.clear();
    srand(1234);

    // 1) Grosse saubere Kistenwand an der Rueckwand (wie im Referenzbild)
    KistenBlock({-9.0f, 0, -16.6f}, 18, 7, 1);
    // 2) Massiver Block rechts hinten
    KistenBlock({10.0f, 0, -15.5f}, 10, 6, 9, 0.0f, 0.25f);
    // 3) Treppen-Pyramiden
    KistenPyramide({-20.0f, 0, -8.0f}, 9, 2);
    KistenPyramide({-20.0f, 0, 4.0f}, 7, 2);
    // 4) Kistenfeld in der Mitte, locker und unregelmaessig
    KistenBlock({-6.0f, 0, -5.0f}, 10, 3, 5, 0.0f, 0.45f);
    // 5) Gedrehte Stapel
    KistenBlock({9.0f, 0, 2.0f}, 4, 4, 4, 0.35f, 0.3f);
    KistenBlock({14.0f, 0, 9.0f}, 3, 3, 3, -0.5f, 0.2f);
    // 6) Lose einzelne Kisten verstreut
    for (int i = 0; i < 60; i++) {
        Vector3 p = {Zufall(-21, 21), 0, Zufall(-2, 15)};
        if (fabsf(p.x) < 3 && fabsf(p.z - 10) < 3) continue;  // Startbereich frei
        int s = NeueSaeule();
        int h = Zufall(0, 1) < 0.3f ? 2 : 1;
        float g = Zufall(-0.6f, 0.6f);
        for (int iy = 0; iy < h; iy++) KisteHinzufuegen({p.x, iy * KISTE_H, p.z}, g, s);
    }
    TraceLog(LOG_INFO, "Level: %d Kisten (%s)", (int)S.kisten.size(),
             S.modus == Modus::FEST ? "fest" : "Physik");
    S.physik.OptimizeBroadPhase();
}

// ---------------------------------------------------------------------------
// Zerstoerung
// ---------------------------------------------------------------------------
static void PickupsSpawnen(Vector3 pos, Vector3 schubRichtung) {
    int anzahl = 4 + rand() % 4;
    bool gold = Zufall(0, 1) < 0.15f;
    LogZeile("[CRATED] t=%.2f BRUCH quelle=%s pos=(%.1f %.1f %.1f) truemmer=14 silber=%d gold=%d modus=%s",
             GetTime(), quelle, pos.x, pos.y, pos.z, anzahl, gold ? 1 : 0,
             S.modus == Modus::FEST ? "fest" : "physik");
    for (int i = 0; i < anzahl + (gold ? 1 : 0); i++) {
        Pickup p;
        p.gold = gold && i == anzahl;
        p.pos = Vector3Add(pos, {Zufall(-0.2f, 0.2f), 0.1f, Zufall(-0.2f, 0.2f)});
        float w = Zufall(0, 2 * PI);
        float v = Zufall(1.5f, 3.5f);
        p.vel = {cosf(w) * v + schubRichtung.x * 1.5f, Zufall(5.0f, 8.0f), sinf(w) * v + schubRichtung.z * 1.5f};
        p.drehung = Zufall(0, 2 * PI);
        S.pickups.push_back(p);
        S.pickupsGespawnt++;
    }
}

static void TruemmerSpawnen(const Kiste &k, Vector3 schubRichtung) {
    static const int plan[] = {T_PLANKE_LANG, T_PLANKE_LANG, T_PLANKE_KURZ, T_PLANKE_KURZ,
                               T_PLANKE_KURZ, T_LEISTE, T_LEISTE, T_DECKEL, T_ECKWINKEL,
                               T_ECKWINKEL, T_SPLITTER, T_SPLITTER, T_SPLITTER, T_SPLITTER};
    for (int typ : plan) {
        Truemmer t;
        t.typ = typ;
        Vector3 off = {Zufall(-0.4f, 0.4f), Zufall(-0.3f, 0.35f), Zufall(-0.4f, 0.4f)};
        t.pos = Vector3Add(k.pos, off);
        Vector3 raus = Vector3Normalize(Vector3Add(off, {0, 0.35f, 0}));
        float tempo = Zufall(3.0f, 7.5f) * (typ == T_SPLITTER ? 1.3f : 1.0f);
        t.vel = Vector3Add(Vector3Scale(raus, tempo), Vector3Scale(schubRichtung, 3.0f));
        t.vel.y += Zufall(2.0f, 4.5f);
        t.rot = QuaternionFromEuler(Zufall(0, 6), Zufall(0, 6), Zufall(0, 6));
        t.achse = Vector3Normalize({Zufall(-1, 1), Zufall(-1, 1), Zufall(-1, 1)});
        t.drehung = Zufall(6.0f, 16.0f);
        t.maxLeben = t.leben = Zufall(1.4f, 2.2f);
        S.truemmer.push_back(t);
    }
}

static void KisteZerstoeren(int index, Vector3 schubRichtung) {
    Kiste &k = S.kisten[index];
    if (!k.aktiv) return;
    k.aktiv = false;
    S.kistenZerstoert++;
    D.zerstoertImFrame++;
    JPH::BodyInterface &bi = S.physik.GetBodyInterface();
    bi.RemoveBody(k.body);
    bi.DestroyBody(k.body);

    TruemmerSpawnen(k, schubRichtung);
    PickupsSpawnen(k.pos, schubRichtung);
    S.blitze.push_back({k.pos, 0.0f, 0.18f, 1.1f, Color{255, 220, 150, 255}});
    S.sKnacks.Spielen(Zufall(0.85f, 1.15f), 0.8f);
    S.kameraWackeln = std::max(S.kameraWackeln, 0.12f);

    if (S.modus == Modus::FEST) {
        // Alle Kisten darueber in derselben Spalte fallen senkrecht nach
        if (k.saeule >= 0) {
            bool drueber = false;
            for (int i : S.saeulen[k.saeule]) {
                if (i == index) { drueber = true; continue; }
                if (drueber && S.kisten[i].aktiv) S.kisten[i].faellt = true;
            }
        }
    } else {
        // Physik: Nachbarn aufwecken, damit sie nachrutschen und purzeln
        JPH::Vec3 p = J(k.pos);
        JPH::AABox box(p - JPH::Vec3(1.2f, 0.6f, 1.2f), p + JPH::Vec3(1.2f, 8.0f, 1.2f));
        bi.ActivateBodiesInAABox(box, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter());
    }
}

static int KisteVonBody(JPH::BodyID id) {
    JPH::uint64 ud = S.physik.GetBodyInterfaceNoLock().GetUserData(id);
    if (ud == 0) return -1;
    int i = (int)ud - 1;
    if (i < 0 || i >= (int)S.kisten.size() || !S.kisten[i].aktiv) return -1;
    return i;
}

// ---------------------------------------------------------------------------
// Spieler
// ---------------------------------------------------------------------------
static Vector3 FigurPos() { return R(JPH::Vec3(S.figur->GetPosition())); }

static void FigurErzeugen(Vector3 start) {
    const float radius = 0.35f, hoehe = 1.6f;
    const float zylinder = hoehe - 2 * radius;
    JPH::Ref<JPH::CharacterVirtualSettings> s = new JPH::CharacterVirtualSettings();
    s->mMaxSlopeAngle = JPH::DegreesToRadians(50.0f);
    s->mShape = JPH::RotatedTranslatedShapeSettings(JPH::Vec3(0, 0.5f * zylinder + radius, 0),
                                                    JPH::Quat::sIdentity(),
                                                    new JPH::CapsuleShape(0.5f * zylinder, radius))
                    .Create()
                    .Get();
    s->mMass = 80.0f;
    s->mMaxStrength = 900.0f;   // stark genug, um Physik-Kisten anzurempeln
    s->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -radius);
    S.figur = new JPH::CharacterVirtual(s, JPH::RVec3(start.x, start.y, start.z),
                                        JPH::Quat::sIdentity(), 0, &S.physik);
}

static Vector3 KameraVorwaerts() {
    return {sinf(S.blickGier) * cosf(S.blickNick), -sinf(S.blickNick), cosf(S.blickGier) * cosf(S.blickNick)};
}

struct Eingabe {
    Vector2 bewegung{0, 0};
    Vector2 maus{0, 0};
    bool springen = false, schlagen = false, schiessen = false;
};

static void FigurAktualisieren(float dt, const Eingabe &in) {
    // Bewegung relativ zur Kamera
    Vector3 vor = {sinf(S.blickGier), 0, cosf(S.blickGier)};
    Vector3 rechts = {-vor.z, 0, vor.x};
    Vector3 wunsch = Vector3Add(Vector3Scale(vor, in.bewegung.y), Vector3Scale(rechts, in.bewegung.x));
    if (Vector3Length(wunsch) > 1.0f) wunsch = Vector3Normalize(wunsch);
    const float tempo = 7.5f;

    S.figur->UpdateGroundVelocity();
    JPH::Vec3 v = S.figur->GetLinearVelocity();
    bool amBoden = S.figur->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
    float lerp = amBoden ? 1.0f - expf(-14.0f * dt) : 1.0f - expf(-4.0f * dt);
    float vx = v.GetX() + (wunsch.x * tempo - v.GetX()) * lerp;
    float vz = v.GetZ() + (wunsch.z * tempo - v.GetZ()) * lerp;
    float vy = v.GetY();
    if (amBoden) {
        vy = S.figur->GetGroundVelocity().GetY();
        if (in.springen) vy = 7.5f;
    }
    vy += GRAVITATION * dt;
    S.figur->SetLinearVelocity(JPH::Vec3(vx, vy, vz));

    JPH::CharacterVirtual::ExtendedUpdateSettings eus;
    S.figur->ExtendedUpdate(dt, JPH::Vec3(0, GRAVITATION, 0), eus,
                            S.physik.GetDefaultBroadPhaseLayerFilter(Layers::BEWEGLICH),
                            S.physik.GetDefaultLayerFilter(Layers::BEWEGLICH), JPH::BodyFilter(),
                            JPH::ShapeFilter(), *S.temp);

    // Figur dreht sich in Laufrichtung (beim Schiessen in Blickrichtung)
    float ziel = S.figurGier;
    if (S.schussCooldown > 0.0f || in.schiessen) ziel = S.blickGier;
    else if (S.hammerT < 0.0f && Vector3Length(wunsch) > 0.1f) ziel = atan2f(wunsch.x, wunsch.z);
    float diff = remainderf(ziel - S.figurGier, 2 * PI);
    S.figurGier += diff * (1.0f - expf(-16.0f * dt));

    // Nahkampf: Hammer
    if (in.schlagen && S.hammerT < 0.0f) {
        S.hammerT = 0.0f;
        S.hammerTraf = false;
        S.zielhilfe = -1.0f;
        // Zielhilfe: zur naechsten Kiste vor der Figur drehen (wie ein Schlag "einrastet")
        Vector3 fp = FigurPos();
        // Richtung: Laufrichtung, sonst Blickrichtung der Kamera
        float basisGier = Vector3Length(wunsch) > 0.1f ? atan2f(wunsch.x, wunsch.z) : S.blickGier;
        float beste = 1e9f;
        for (const Kiste &k : S.kisten) {
            if (!k.aktiv || k.pos.y > fp.y + 2.2f) continue;
            Vector3 d = {k.pos.x - fp.x, 0, k.pos.z - fp.z};
            float dist = Vector3Length(d);
            if (dist > 2.6f || dist < 0.01f) continue;
            float winkel = fabsf(remainderf(atan2f(d.x, d.z) - basisGier, 2 * PI));
            if (winkel > 1.2f) continue;
            float wertung = dist + winkel;
            if (wertung < beste) { beste = wertung; S.figurGier = atan2f(d.x, d.z); S.zielhilfe = dist; }
        }
        S.sSchwung.Spielen(Zufall(0.9f, 1.1f), 0.5f);
    }
    if (S.hammerT >= 0.0f) {
        S.hammerT += dt;
        if (!S.hammerTraf && S.hammerT > 0.09f) {
            S.hammerTraf = true;
            Vector3 fp = FigurPos();
            Vector3 vorF = {sinf(S.figurGier), 0, cosf(S.figurGier)};
            Vector3 treffpunkt = Vector3Add(fp, Vector3Add(Vector3Scale(vorF, 0.95f), {0, 0.7f, 0}));
            // die (hoechstens 3) naechsten Kisten im Schlagbereich vor der Figur
            std::vector<std::pair<float, int>> kandidaten;
            // Trefferkegel vor der Figur statt Kugel: robust, auch wenn Physik-Kisten
            // beim Anlaufen ein Stueck weggeschoben wurden
            for (int i = 0; i < (int)S.kisten.size(); i++) {
                const Kiste &k = S.kisten[i];
                if (!k.aktiv || k.pos.y > fp.y + 2.2f || k.pos.y < fp.y - 1.0f) continue;
                Vector3 d = {k.pos.x - fp.x, 0, k.pos.z - fp.z};
                float dist = Vector3Length(d);
                if (dist > 2.1f) continue;
                float winkel = dist > 0.01f ? acosf(Clamp(Vector3DotProduct(Vector3Scale(d, 1.0f / dist), vorF), -1, 1)) : 0;
                if (winkel > 1.0f && dist > 0.9f) continue;
                kandidaten.push_back({dist + fabsf(k.pos.y - (fp.y + 0.45f)) * 0.5f, i});
            }
            std::sort(kandidaten.begin(), kandidaten.end());
            int getroffen = 0;
            float naechsteDist = -1, naechsterWinkel = -1;
            int naechste = -1;
            {   // naechste Kiste ueberhaupt (auch ausserhalb des Kegels) fuers Log
                float b = 1e9f;
                for (int i = 0; i < (int)S.kisten.size(); i++) {
                    const Kiste &k = S.kisten[i];
                    if (!k.aktiv) continue;
                    Vector3 d = {k.pos.x - fp.x, 0, k.pos.z - fp.z};
                    float dist = Vector3Length(d);
                    if (dist < b) {
                        b = dist; naechste = i; naechsteDist = dist;
                        naechsterWinkel = dist > 0.01f ? acosf(Clamp(Vector3DotProduct(Vector3Scale(d, 1.0f / dist), vorF), -1, 1)) * RAD2DEG : 0;
                    }
                }
            }
            quelle = "Hammer";
            for (auto &kd : kandidaten) {
                if (getroffen >= 3) break;
                KisteZerstoeren(kd.second, vorF);
                getroffen++;
            }
            LogZeile("[CRATED] t=%.2f SCHLAG treffer=%d kandidaten=%d naechste_kiste=%d dist=%.2f winkel=%.0fGrad "
                     "kegel=2.1m/57Grad max=3 zielhilfe=%s%.2f dauer=0.32s hitstop=%s modus=%s",
                     GetTime(), getroffen, (int)kandidaten.size(), naechste, naechsteDist, naechsterWinkel,
                     S.zielhilfe >= 0 ? "ja/" : "nein", S.zielhilfe >= 0 ? S.zielhilfe : 0.0f,
                     getroffen ? "0.05s" : "nein", S.modus == Modus::FEST ? "fest" : "physik");
            if (S.modus == Modus::PHYSIK) {   // Druckwelle schubst Nachbarn
                JPH::BodyInterface &bi = S.physik.GetBodyInterface();
                for (Kiste &k : S.kisten) {
                    if (!k.aktiv) continue;
                    float d = Vector3Distance(k.pos, treffpunkt);
                    if (d < 2.6f) {
                        Vector3 r = Vector3Normalize(Vector3Add(Vector3Subtract(k.pos, fp), {0, 0.3f, 0}));
                        bi.AddImpulse(k.body, J(Vector3Scale(r, 60.0f * (2.6f - d))));
                    }
                }
            }
            S.schlaege++;
            if (getroffen) S.schlaegeTreffer++;
            if (getroffen) {
                S.kameraWackeln = std::max(S.kameraWackeln, 0.18f);
                S.hitstop = 0.05f;
            }
        }
        if (S.hammerT > 0.32f) S.hammerT = -1.0f;
    }

    // Fernkampf: Blaster (gedrueckt halten = Dauerfeuer)
    S.schussCooldown = std::max(0.0f, S.schussCooldown - dt);
    S.rueckstoss = std::max(0.0f, S.rueckstoss - dt * 6.0f);
    if (in.schiessen && S.schussCooldown <= 0.0f) {
        S.schussCooldown = 0.13f;
        S.rueckstoss = 1.0f;
        Vector3 fp = FigurPos();
        Vector3 vorF = {sinf(S.figurGier), 0, cosf(S.figurGier)};
        Vector3 linksF = {vorF.z, 0, -vorF.x};
        Vector3 muendung = Vector3Add(fp, Vector3Add(Vector3Add(Vector3Scale(vorF, 0.75f), Vector3Scale(linksF, 0.45f)), {0, 1.0f, 0}));
        // Ziel: Fadenkreuz-Strahl der Kamera
        Vector3 kamVor = KameraVorwaerts();
        Vector3 kamPos = Vector3Add(Vector3Add(fp, {0, 1.7f, 0}), Vector3Scale(kamVor, -6.0f));
        JPH::RRayCast strahl{JPH::RVec3(kamPos.x, kamPos.y, kamPos.z), J(Vector3Scale(kamVor, 80.0f))};
        JPH::RayCastResult treffer;
        Vector3 zielPunkt = Vector3Add(kamPos, Vector3Scale(kamVor, 80.0f));
        if (S.physik.GetNarrowPhaseQuery().CastRay(strahl, treffer))
            zielPunkt = Vector3Add(kamPos, Vector3Scale(kamVor, 80.0f * treffer.mFraction));
        Vector3 dir = Vector3Normalize(Vector3Subtract(zielPunkt, muendung));
        S.projektile.push_back({muendung, dir, 2.5f});
        S.schuesse++;
        S.blitze.push_back({muendung, 0.0f, 0.06f, 0.25f, Color{140, 255, 110, 255}});
        S.sSchuss.Spielen(Zufall(0.95f, 1.05f), 0.45f);
    }
}

// ---------------------------------------------------------------------------
// Simulation der Effekte
// ---------------------------------------------------------------------------
static void KistenFestAktualisieren(float dt) {
    JPH::BodyInterface &bi = S.physik.GetBodyInterfaceNoLock();
    for (int i = 0; i < (int)S.kisten.size(); i++) {
        Kiste &k = S.kisten[i];
        if (!k.aktiv) continue;
        k.stauchen = std::max(0.0f, k.stauchen - dt * 5.0f);
        if (!k.faellt) continue;
        // Auflage: oberste aktive Kiste unter dieser in derselben Spalte
        float auflage = KISTE_H * 0.5f;
        bool unten = true;
        for (int j : S.saeulen[k.saeule]) {
            if (j == i) { unten = false; continue; }
            if (unten && S.kisten[j].aktiv) auflage = S.kisten[j].pos.y + KISTE_H;
        }
        k.vy += GRAVITATION * dt;
        k.pos.y += k.vy * dt;
        if (k.pos.y <= auflage) {
            k.pos.y = auflage;
            if (k.vy < -2.0f) k.stauchen = 1.0f;
            k.vy = 0.0f;
            k.faellt = false;
            for (int j : S.saeulen[k.saeule])  // wenn die Stuetze selbst noch faellt
                if (S.kisten[j].aktiv && S.kisten[j].faellt && S.kisten[j].pos.y < k.pos.y) k.faellt = true;
        }
        bi.SetPosition(k.body, JPH::RVec3(k.pos.x, k.pos.y, k.pos.z), JPH::EActivation::DontActivate);
    }
}

static void KistenPhysikLesen() {
    JPH::BodyInterface &bi = S.physik.GetBodyInterfaceNoLock();
    for (Kiste &k : S.kisten) {
        if (!k.aktiv) continue;
        k.vorPos = k.pos;
        k.vorRot = k.rot;
        if (!bi.IsActive(k.body)) continue;
        JPH::RVec3 p;
        JPH::Quat q;
        bi.GetPositionAndRotation(k.body, p, q);
        k.pos = {(float)p.GetX(), (float)p.GetY(), (float)p.GetZ()};
        k.rot = {q.GetX(), q.GetY(), q.GetZ(), q.GetW()};
        if (k.pos.y < -10.0f) { quelle = "Absturz"; KisteZerstoeren((int)(&k - S.kisten.data()), {0, 0, 0}); }
    }
}

static void EffekteAktualisieren(float dt) {
    // Truemmer: einfache Ballistik mit Bodenabprall, schrumpfen am Ende
    for (Truemmer &t : S.truemmer) {
        t.leben -= dt;
        t.vel.y += GRAVITATION * dt;
        t.pos = Vector3Add(t.pos, Vector3Scale(t.vel, dt));
        if (t.pos.y < 0.05f) {
            t.pos.y = 0.05f;
            if (t.vel.y < 0) t.vel.y *= -0.3f;
            t.vel.x *= 0.7f;
            t.vel.z *= 0.7f;
            t.drehung *= 0.7f;
        }
        t.rot = QuaternionNormalize(QuaternionMultiply(QuaternionFromAxisAngle(t.achse, t.drehung * dt), t.rot));
    }
    S.truemmer.erase(std::remove_if(S.truemmer.begin(), S.truemmer.end(),
                                    [](const Truemmer &t) { return t.leben <= 0.0f; }),
                     S.truemmer.end());

    // Pickups: rausspringen, kurz liegen, dann magnetisch zum Spieler
    Vector3 ziel = Vector3Add(FigurPos(), {0, 0.9f, 0});
    for (Pickup &p : S.pickups) {
        p.alter += dt;
        p.drehung += dt * (p.magnet ? 14.0f : 4.0f);
        float abstand = Vector3Distance(p.pos, ziel);
        if (!p.magnet && p.alter > 0.45f && abstand < 7.5f) p.magnet = true;
        if (p.magnet) {
            p.sog += dt;
            float tempo = 6.0f + 40.0f * p.sog * p.sog + 10.0f * p.sog;
            Vector3 dir = Vector3Normalize(Vector3Subtract(ziel, p.pos));
            Vector3 sollV = Vector3Scale(dir, tempo);
            p.vel = Vector3Lerp(p.vel, sollV, 1.0f - expf(-10.0f * dt));
            p.pos = Vector3Add(p.pos, Vector3Scale(p.vel, dt));
            if (Vector3Distance(p.pos, ziel) < 0.55f) {
                p.alter = -1.0f;   // eingesammelt
                if (p.gold) { S.gold++; S.goldPop = 1.0f; }
                else { S.silber++; S.silberPop = 1.0f; }
                S.combo++;
                S.pickupsGesammelt++;
                S.comboTimer = 0.7f;
                float pitch = std::min(1.0f + 0.035f * S.combo, 2.2f) * (p.gold ? 0.8f : 1.0f);
                S.sPling.Spielen(pitch, p.gold ? 0.9f : 0.55f);
            }
        } else {
            p.vel.y += GRAVITATION * dt;
            p.pos = Vector3Add(p.pos, Vector3Scale(p.vel, dt));
            if (p.pos.y < 0.25f) {
                p.pos.y = 0.25f;
                if (p.vel.y < 0) p.vel.y *= -0.45f;
                p.vel.x *= 0.8f;
                p.vel.z *= 0.8f;
            }
        }
    }
    S.pickups.erase(std::remove_if(S.pickups.begin(), S.pickups.end(),
                                   [](const Pickup &p) { return p.alter < 0.0f; }),
                    S.pickups.end());
    S.comboTimer -= dt;
    if (S.comboTimer <= 0.0f) S.combo = 0;

    // Projektile: Strahl pro Schritt gegen die Physikwelt
    for (Projektil &pr : S.projektile) {
        float schritt = 45.0f * dt;
        pr.leben -= dt;
        JPH::RRayCast strahl{JPH::RVec3(pr.pos.x, pr.pos.y, pr.pos.z), J(Vector3Scale(pr.dir, schritt))};
        JPH::RayCastResult treffer;
        if (S.physik.GetNarrowPhaseQuery().CastRay(strahl, treffer)) {
            Vector3 punkt = Vector3Add(pr.pos, Vector3Scale(pr.dir, schritt * treffer.mFraction));
            int k = KisteVonBody(treffer.mBodyID);
            if (k >= 0) { quelle = "Blaster"; KisteZerstoeren(k, pr.dir); S.schuesseTreffer++; }
            S.blitze.push_back({punkt, 0.0f, 0.12f, 0.45f, Color{160, 255, 120, 255}});
            pr.leben = -1.0f;
            continue;
        }
        pr.pos = Vector3Add(pr.pos, Vector3Scale(pr.dir, schritt));
        if (pr.pos.y < 0.0f) pr.leben = -1.0f;
    }
    S.projektile.erase(std::remove_if(S.projektile.begin(), S.projektile.end(),
                                      [](const Projektil &p) { return p.leben <= 0.0f; }),
                       S.projektile.end());

    for (Blitz &b : S.blitze) b.t += dt;
    S.blitze.erase(std::remove_if(S.blitze.begin(), S.blitze.end(),
                                  [](const Blitz &b) { return b.t >= b.dauer; }),
                   S.blitze.end());

    S.silberPop = std::max(0.0f, S.silberPop - dt * 5.0f);
    S.goldPop = std::max(0.0f, S.goldPop - dt * 4.0f);
    S.kameraWackeln = std::max(0.0f, S.kameraWackeln - dt);
}

// ---------------------------------------------------------------------------
// Zeichnen
// ---------------------------------------------------------------------------
static void RaumZeichnen() {
    // Boden 2-m-Platten, vor der Rueckwand eine Reihe mit Warnrand
    for (float x = -RAUM_X + 1; x < RAUM_X; x += 2)
        for (float z = -RAUM_Z + 1; z < RAUM_Z; z += 2) {
            bool warn = z > -RAUM_Z + 2.5f && z < -RAUM_Z + 3.5f;
            Matrix m = MatrixTranslate(x, 0, z);
            (warn ? M_BODEN_WARN : M_BODEN).instanzen.push_back(m);
        }
    // Waende: Front zeigt im Modell nach +Z
    auto wandReihe = [](float laenge, float gier, Vector3 basis, Vector3 richtung) {
        Quaternion q = QuaternionFromAxisAngle({0, 1, 0}, gier);
        int n = (int)(laenge / 2);
        for (int i = 0; i < n; i++) {
            Vector3 p = Vector3Add(basis, Vector3Scale(richtung, 1.0f + 2.0f * i));
            M_WAND.instanzen.push_back(Trafo(p, q));
            if (i % 3 == 0 && i > 0) {
                Vector3 s = Vector3Add(basis, Vector3Scale(richtung, 2.0f * i));
                Vector3 innen = Vector3RotateByQuaternion({0, 0, 0.15f}, q);
                M_SAEULE.instanzen.push_back(Trafo(Vector3Add(s, innen), q));
            }
        }
    };
    wandReihe(2 * RAUM_X, 0.0f, {-RAUM_X, 0, -RAUM_Z - 0.1f}, {1, 0, 0});
    wandReihe(2 * RAUM_X, PI, {-RAUM_X, 0, RAUM_Z + 0.1f}, {1, 0, 0});
    wandReihe(2 * RAUM_Z, PI / 2, {-RAUM_X - 0.1f, 0, -RAUM_Z}, {0, 0, 1});
    wandReihe(2 * RAUM_Z, -PI / 2, {RAUM_X + 0.1f, 0, -RAUM_Z}, {0, 0, 1});
    InstanzenZeichnen(M_BODEN);
    InstanzenZeichnen(M_BODEN_WARN);
    InstanzenZeichnen(M_WAND);
    InstanzenZeichnen(M_SAEULE);
}

static void WeltZeichnen() {
    RaumZeichnen();

    for (const Kiste &kOrig : S.kisten) {
        if (!kOrig.aktiv) continue;
        Kiste k = kOrig;
        if (S.modus == Modus::PHYSIK) {   // zwischen den Physikschritten interpolieren
            k.pos = Vector3Lerp(kOrig.vorPos, kOrig.pos, S.alpha);
            k.rot = QuaternionSlerp(kOrig.vorRot, kOrig.rot, S.alpha);
        }
        float st = sinf(k.stauchen * PI) * 0.12f;   // kurzer Squash bei Landung
        Matrix m = MatrixTranslate(0, -KISTE_H * 0.5f, 0);
        m = MatrixMultiply(m, MatrixScale(1.0f + st * 0.5f, 1.0f - st, 1.0f + st * 0.5f));
        m = MatrixMultiply(m, QuaternionToMatrix(k.rot));
        m = MatrixMultiply(m, MatrixTranslate(k.pos.x, k.pos.y, k.pos.z));
        M_KISTE.instanzen.push_back(m);
    }
    InstanzenZeichnen(M_KISTE);

    for (const Truemmer &t : S.truemmer) {
        float s = std::min(1.0f, t.leben / 0.35f);
        M_TRUEMMER[t.typ].instanzen.push_back(Trafo(t.pos, t.rot, s));
    }
    for (Modell &m : M_TRUEMMER) InstanzenZeichnen(m);

    for (const Pickup &p : S.pickups) {
        float wippen = p.magnet ? 0.0f : sinf(p.alter * 6.0f) * 0.05f;
        Quaternion q = QuaternionFromAxisAngle({0, 1, 0}, p.drehung);
        Vector3 pos = Vector3Add(p.pos, {0, wippen, 0});
        (p.gold ? M_GOLD : M_SILBER).instanzen.push_back(Trafo(pos, q, p.gold ? 1.6f : 1.4f));
    }
    InstanzenZeichnen(M_SILBER, 0.25f);
    InstanzenZeichnen(M_GOLD, 0.35f);

    for (const Projektil &pr : S.projektile) {
        Quaternion q = QuaternionFromVector3ToVector3({0, 0, 1}, pr.dir);
        M_PROJEKTIL.instanzen.push_back(Trafo(pr.pos, q, 1.6f));
    }
    InstanzenZeichnen(M_PROJEKTIL, 1.0f);

    // Spielfigur mit Hammer (rechte Hand) und Blaster (linke Hand)
    Vector3 fp = FigurPos();
    Quaternion qf = QuaternionFromAxisAngle({0, 1, 0}, S.figurGier);
    EinzelnZeichnen(M_FIGUR, Trafo(fp, qf));

    float schwung = 0.0f;   // Hammer: ausholen -> durchziehen
    if (S.hammerT >= 0.0f) {
        float t = S.hammerT / 0.32f;
        schwung = t < 0.25f ? -1.1f * (t / 0.25f) : -1.1f + 3.0f * std::min(1.0f, (t - 0.25f) / 0.3f);
        if (t > 0.7f) schwung = 1.9f * (1.0f - (t - 0.7f) / 0.3f);
    }
    Matrix hm = MatrixMultiply(MatrixRotateX(0.35f + schwung), MatrixTranslate(-0.47f, 0.80f, 0.05f));
    hm = MatrixMultiply(hm, MatrixMultiply(QuaternionToMatrix(qf), MatrixTranslate(fp.x, fp.y, fp.z)));
    EinzelnZeichnen(M_HAMMER, hm);

    Matrix bm = MatrixTranslate(0.47f, 1.0f, 0.25f - 0.08f * S.rueckstoss);
    bm = MatrixMultiply(bm, MatrixMultiply(QuaternionToMatrix(qf), MatrixTranslate(fp.x, fp.y, fp.z)));
    EinzelnZeichnen(M_BLASTER, bm);

    // Blob-Schatten unter der Figur
    rlDisableDepthMask();
    DrawCylinder({fp.x, 0.02f, fp.z}, 0.45f, 0.45f, 0.01f, 16, Fade(Color{20, 10, 40, 255}, 0.45f));
    // Blitze (additiv)
    BeginBlendMode(BLEND_ADDITIVE);
    for (const Blitz &b : S.blitze) {
        float t = b.t / b.dauer;
        DrawSphere(b.pos, b.groesse * (0.5f + t), Fade(b.farbe, 0.6f * (1.0f - t)));
    }
    EndBlendMode();
    rlEnableDepthMask();
}

static void HudZeichnen(int breite, int hoehe) {
    // Fadenkreuz
    int cx = breite / 2, cy = hoehe / 2;
    DrawCircleLines(cx, cy, 9, Fade(WHITE, 0.8f));
    DrawCircle(cx, cy, 2, WHITE);

    // Zaehler oben rechts mit Pop-Effekt
    auto zaehler = [&](const char *name, int wert, float pop, Color farbe, int y) {
        float s = 1.0f + 0.35f * pop;
        int fs = (int)(36 * s);
        const char *txt = TextFormat("%s %d", name, wert);
        int w = MeasureText(txt, fs);
        DrawText(txt, breite - w - 28 + 3, y + 3, fs, Fade(BLACK, 0.5f));
        DrawText(txt, breite - w - 28, y, fs, farbe);
    };
    zaehler("Silber", S.silber, S.silberPop, Color{220, 230, 240, 255}, 20);
    zaehler("Gold", S.gold, S.goldPop, Color{255, 190, 40, 255}, 66);
    if (S.combo > 3) {
        const char *c = TextFormat("x%d", S.combo);
        DrawText(c, breite - MeasureText(c, 28) - 28, 112, 28, Color{140, 255, 110, 255});
    }

    DrawRectangle(12, 12, 600, 132, Fade(Color{20, 25, 50, 255}, 0.7f));
    DrawText(TextFormat("Modus: %s   (TAB wechseln, R neu)",
                        S.modus == Modus::FEST ? "Kisten FEST" : "Kisten PHYSIK"), 24, 22, 20,
             Color{255, 200, 80, 255});
    DrawText("WASD laufen, Leertaste springen, Maus umsehen", 24, 50, 18, RAYWHITE);
    DrawText("Linksklick / E: Hammer   Rechtsklick / F: Blaster   F3: Diagnose", 24, 74, 18, RAYWHITE);
    int aktiv = 0;
    for (const Kiste &k : S.kisten) aktiv += k.aktiv;
    DrawText(TextFormat("Kisten: %d   zerstoert: %d   FPS: %d", aktiv, S.kistenZerstoert, GetFPS()),
             24, 104, 18, Color{150, 210, 240, 255});
}

// ---------------------------------------------------------------------------
// Diagnose: F3-Overlay und Logdatei crated_log.txt (Frame-Spitzen > 20 ms)
// ---------------------------------------------------------------------------

static void LogZeile(const char *fmt, ...) {
    if (!D.log) return;
    va_list a;
    va_start(a, fmt);
    vfprintf(D.log, fmt, a);
    va_end(a);
    fputc('\n', D.log);
    fflush(D.log);
}

static void RaylibLog(int level, const char *text, va_list args) {
    if (!D.log || level < LOG_INFO) return;
    static const char *namen[] = {"", "TRACE", "DEBUG", "INFO", "WARN", "ERROR", "FATAL", ""};
    fprintf(D.log, "[raylib %s] ", namen[level < 7 ? level : 7]);
    vfprintf(D.log, text, args);
    fputc('\n', D.log);
}

static void DiagnoseZeichnen() {
    if (!D.overlay) return;
    int x0 = 12, y0 = 160, w = 480, h = 150;
    DrawRectangle(x0, y0, w, h + 118, Fade(BLACK, 0.7f));
    // Linien bei 16,7 ms (60 FPS) und 33 ms
    float skala = h / 40.0f;
    DrawLine(x0, y0 + h - (int)(16.7f * skala), x0 + w, y0 + h - (int)(16.7f * skala), Fade(GREEN, 0.6f));
    DrawLine(x0, y0 + h - (int)(33.3f * skala), x0 + w, y0 + h - (int)(33.3f * skala), Fade(RED, 0.6f));
    for (int i = 0; i < 240; i++) {
        float ms = D.verlauf[(D.pos + i) % 240];
        int bh = (int)std::min((float)h, ms * skala);
        Color c = ms > 20.0f ? RED : ms > 12.0f ? ORANGE : SKYBLUE;
        DrawRectangle(x0 + i * 2, y0 + h - bh, 2, bh, c);
    }
    float jetzt = D.verlauf[(D.pos + 239) % 240];
    JPH::uint aktiv = S.physik.GetNumActiveBodies(JPH::EBodyType::RigidBody);
    DrawText(TextFormat("Frame %.2f ms   Logik %.2f   Physik %.2f   Zeichnen %.2f", jetzt, D.logikMs,
                        D.physikMs, D.zeichnenMs), x0 + 8, y0 + h + 8, 16, RAYWHITE);
    DrawText(TextFormat("Bodies: %u aktiv / %u gesamt", aktiv, S.physik.GetNumBodies()), x0 + 8, y0 + h + 32, 16, RAYWHITE);
    DrawText(TextFormat("Truemmer %d   Pickups %d   Projektile %d", (int)S.truemmer.size(),
                        (int)S.pickups.size(), (int)S.projektile.size()), x0 + 8, y0 + h + 56, 16, RAYWHITE);
    DrawText(TextFormat("Spitzen > 20 ms: %d   (F3 aus)", D.spitzen), x0 + 8, y0 + h + 80, 16,
             D.spitzen ? ORANGE : RAYWHITE);
}


// ---------------------------------------------------------------------------
// Autotest: ein Bot spielt beide Kistenmodi, misst und schreibt einen Bericht
// ---------------------------------------------------------------------------
struct Bot {
    bool an = false;
    int phase = 0;              // 0 = fest, 1 = Physik
    float phaseZeit = 0.0f;
    float phaseDauer = 75.0f;
    int ziel = -1, zielNr = 0;
    bool fern = false;
    float zielZeit = 0.0f, besteDist = 1e9f, fortschritt = 0.0f;
    std::vector<int> sperre;
    int haenger = 0, screenshots = 0;
    std::string schuss;         // angeforderter Screenshot (Dateiname)
    FILE *bericht = nullptr;
    // Messwerte je Phase
    double logikSumme = 0, logikMax = 0, physikSumme = 0, physikMax = 0;
    int frames = 0, maxAktiv = 0, maxTruemmer = 0, maxPickups = 0;
    int pickupsLiegen = 0, pickupsDraussen = 0, kistenDraussen = 0, figurDraussen = 0;
    int startZerstoert = 0;
    bool liegenGemeldet = false, draussenGemeldet = false;
};
static Bot B;

static void BotScreenshot(const char *name) {
    if (B.screenshots >= 10) return;
    B.screenshots++;
    B.schuss = TextFormat("autotest_%02d_%s.png", B.screenshots, name);
}

static void BotPhaseStarten() {
    S.modus = B.phase == 0 ? Modus::FEST : Modus::PHYSIK;
    LevelAufbauen();
    S.figur->SetPosition(JPH::RVec3(0, 0.1f, 10.0f));
    S.figur->SetLinearVelocity(JPH::Vec3::sZero());
    S.schlaege = S.schlaegeTreffer = S.schuesse = S.schuesseTreffer = 0;
    S.pickupsGespawnt = S.pickupsGesammelt = 0;
    B.phaseZeit = 0;
    B.ziel = -1;
    B.sperre.clear();
    B.haenger = 0;
    B.logikSumme = B.logikMax = B.physikSumme = B.physikMax = 0;
    B.frames = B.maxAktiv = B.maxTruemmer = B.maxPickups = 0;
    B.pickupsLiegen = B.pickupsDraussen = B.kistenDraussen = B.figurDraussen = 0;
    B.liegenGemeldet = B.draussenGemeldet = false;
    B.startZerstoert = S.kistenZerstoert;
}

static void BotPhaseBericht() {
    FILE *f = B.bericht;
    if (!f) return;
    int aktiv = 0;
    for (const Kiste &k : S.kisten) aktiv += k.aktiv;
    fprintf(f, "\n=== Phase: Kisten %s (%.0f s Spielzeit) ===\n", B.phase == 0 ? "FEST" : "PHYSIK", B.phaseZeit);
    fprintf(f, "Kisten zerstoert: %d (uebrig %d)\n", S.kistenZerstoert - B.startZerstoert, aktiv);
    fprintf(f, "Nahkampf: %d Schlaege, %d mit Treffer (%.0f %%)\n", S.schlaege, S.schlaegeTreffer,
            S.schlaege ? 100.0 * S.schlaegeTreffer / S.schlaege : 0.0);
    fprintf(f, "Fernkampf: %d Schuesse, %d Kistentreffer (%.0f %%)\n", S.schuesse, S.schuesseTreffer,
            S.schuesse ? 100.0 * S.schuesseTreffer / S.schuesse : 0.0);
    fprintf(f, "Pickups: %d gespawnt, %d eingesammelt, %d noch unterwegs\n", S.pickupsGespawnt,
            S.pickupsGesammelt, (int)S.pickups.size());
    fprintf(f, "Auffaellig: Pickups >10 s liegengeblieben %d, Pickups ausserhalb %d, Kisten ausserhalb %d, "
               "Figur ausserhalb %d, Bot festgesteckt %d\n",
            B.pickupsLiegen, B.pickupsDraussen, B.kistenDraussen, B.figurDraussen, B.haenger);
    fprintf(f, "CPU je Frame: Logik Schnitt %.3f / Max %.2f ms, Physik Schnitt %.3f / Max %.2f ms\n",
            B.logikSumme / std::max(1, B.frames), B.logikMax, B.physikSumme / std::max(1, B.frames), B.physikMax);
    fprintf(f, "Spitzenwerte: aktive Bodies %d, Truemmer %d, Pickups %d\n", B.maxAktiv, B.maxTruemmer, B.maxPickups);
    fflush(f);
}

static void BotSteuern(Eingabe &in, float dt) {
    B.phaseZeit += dt;
    B.zielZeit += dt;
    Vector3 fp = FigurPos();

    // Ziel waehlen: naechste erreichbare Kiste (unterste Lage)
    if (B.ziel < 0 || !S.kisten[B.ziel].aktiv) {
        if (B.ziel >= 0) B.zielNr++;
        B.ziel = -1;
        float beste = 1e9f;
        for (int i = 0; i < (int)S.kisten.size(); i++) {
            const Kiste &k = S.kisten[i];
            if (!k.aktiv || k.pos.y > 1.3f) continue;
            if (std::find(B.sperre.begin(), B.sperre.end(), i) != B.sperre.end()) continue;
            float d = Vector3Distance({k.pos.x, 0, k.pos.z}, {fp.x, 0, fp.z});
            if (d < beste) { beste = d; B.ziel = i; }
        }
        B.fern = (B.zielNr % 3) == 2;
        B.zielZeit = 0;
        B.besteDist = 1e9f;
        B.fortschritt = 0;
        if (B.ziel < 0) return;
    }
    const Kiste &k = S.kisten[B.ziel];
    Vector3 d = {k.pos.x - fp.x, 0, k.pos.z - fp.z};
    float dist = Vector3Length(d);
    if (dist < B.besteDist - 0.25f) { B.besteDist = dist; B.fortschritt = 0; }
    B.fortschritt += dt;

    if (!B.fern) {
        S.blickGier = atan2f(d.x, d.z);
        S.blickNick = 0.3f;
        if (dist > 1.45f) in.bewegung.y = 1;
        else if (S.hammerT < 0.0f) in.schlagen = true;
    } else {
        Vector3 schulter = Vector3Add(fp, {0, 1.7f, 0});
        Vector3 rechts = {-cosf(S.blickGier), 0, sinf(S.blickGier)};
        schulter = Vector3Add(schulter, Vector3Scale(rechts, -0.6f));
        Vector3 z = Vector3Subtract(k.pos, schulter);
        S.blickGier = atan2f(z.x, z.z);
        S.blickNick = atan2f(-z.y, sqrtf(z.x * z.x + z.z * z.z));
        if (dist > 7.0f) in.bewegung.y = 1;
        else if (dist < 3.5f) in.bewegung.y = -1;
        else in.schiessen = true;
        B.fortschritt = std::min(B.fortschritt, B.zielZeit < 4.0f ? 0.0f : B.fortschritt);
    }

    if (B.fortschritt > 4.0f || B.zielZeit > 8.0f) {   // kommt nicht weiter
        B.haenger++;
        if (B.haenger <= 3) BotScreenshot(TextFormat("haenger_%s", B.phase == 0 ? "fest" : "physik"));
        if (B.bericht)
            fprintf(B.bericht, "Haenger: Ziel-Kiste %d bei (%.1f, %.1f, %.1f), Figur bei (%.1f, %.1f, %.1f), %s\n",
                    B.ziel, k.pos.x, k.pos.y, k.pos.z, fp.x, fp.y, fp.z, B.fern ? "Fernkampf" : "Nahkampf");
        B.sperre.push_back(B.ziel);
        B.ziel = -1;
    }
}

static void BotMessen() {
    B.frames++;
    B.logikSumme += D.logikMs;
    B.logikMax = std::max(B.logikMax, D.logikMs);
    B.physikSumme += D.physikMs;
    B.physikMax = std::max(B.physikMax, D.physikMs);
    B.maxAktiv = std::max(B.maxAktiv, (int)S.physik.GetNumActiveBodies(JPH::EBodyType::RigidBody));
    B.maxTruemmer = std::max(B.maxTruemmer, (int)S.truemmer.size());
    B.maxPickups = std::max(B.maxPickups, (int)S.pickups.size());
    if (B.frames % 60 != 0) return;   // einmal pro Sekunde pruefen
    int liegen = 0, draussenP = 0, draussenK = 0;
    auto draussen = [](Vector3 p) {
        return fabsf(p.x) > RAUM_X + 0.5f || fabsf(p.z) > RAUM_Z + 0.5f || p.y < -0.5f;
    };
    for (const Pickup &p : S.pickups) {
        if (p.alter > 10.0f && !p.magnet) liegen++;
        if (draussen(p.pos)) draussenP++;
    }
    for (const Kiste &k : S.kisten)
        if (k.aktiv && draussen(k.pos)) draussenK++;
    B.pickupsLiegen = std::max(B.pickupsLiegen, liegen);
    B.pickupsDraussen = std::max(B.pickupsDraussen, draussenP);
    B.kistenDraussen = std::max(B.kistenDraussen, draussenK);
    if (draussen(FigurPos())) B.figurDraussen++;
    if (liegen > 0 && !B.liegenGemeldet) { B.liegenGemeldet = true; BotScreenshot("pickups_liegen"); }
    if ((draussenK || draussenP) && !B.draussenGemeldet) { B.draussenGemeldet = true; BotScreenshot("ausserhalb"); }
}

// ---------------------------------------------------------------------------
// Hauptprogramm
// ---------------------------------------------------------------------------
int main(int argc, char **argv) {
    // --demo <frames> <datei>: automatischer Ablauf mit Screenshot (Tests)
    int demoFrames = 0;
    const char *demoDatei = "crated_demo.png";
    bool demoPhysik = false, demoSchnell = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--demo") && i + 2 < argc) {
            demoFrames = atoi(argv[i + 1]);
            demoDatei = argv[i + 2];
        }
        if (!strcmp(argv[i], "--physik")) demoPhysik = true;
        if (!strcmp(argv[i], "--schnell")) demoSchnell = true;
        if (!strcmp(argv[i], "--autotest")) { B.an = true; demoFrames = 1 << 30; }
        if (!strcmp(argv[i], "--dauer") && i + 1 < argc) B.phaseDauer = (float)atof(argv[i + 1]);
    }

    {
        // Log neben der exe
        ChangeDirectory(GetApplicationDirectory());
        D.log = fopen("crated_log.txt", "w");
        time_t t = time(nullptr);
        LogZeile("Crated Prototyp - Log vom %s", ctime(&t));
        SetTraceLogCallback(RaylibLog);
    }
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | (demoFrames ? 0 : FLAG_VSYNC_HINT));
    InitWindow(1600, 900, "Crated – Prototyp");
    InitAudioDevice();
    if (!demoFrames) {
        DisableCursor();
        // Bildrate begrenzen (falls der Treiber VSync ignoriert): Monitor-Hz
        // Kein festes FPS-Limit vorab: greift VSync, taktet der Monitor sauber.
        // Ob VSync wirklich aktiv ist, wird in den ersten Frames gemessen (s. Schleife).
    }
    ChangeDirectory(GetApplicationDirectory());

    // Shader
    G.instanz = LoadShaderFromMemory(VS_INSTANZ, FS_LICHT);
    G.instanz.locs[SHADER_LOC_MATRIX_MVP] = GetShaderLocation(G.instanz, "mvp");
    G.instanz.locs[SHADER_LOC_MATRIX_MODEL] = GetShaderLocationAttrib(G.instanz, "instanceTransform");
    G.einzeln = LoadShaderFromMemory(VS_EINZELN, FS_LICHT);
    G.einzeln.locs[SHADER_LOC_MATRIX_MVP] = GetShaderLocation(G.einzeln, "mvp");
    G.einzeln.locs[SHADER_LOC_MATRIX_MODEL] = GetShaderLocation(G.einzeln, "matModel");
    G.locSonneI = GetShaderLocation(G.instanz, "sonnenRichtung");
    G.locKameraI = GetShaderLocation(G.instanz, "kameraPos");
    G.locLeuchtenI = GetShaderLocation(G.instanz, "leuchten");
    G.locSonneE = GetShaderLocation(G.einzeln, "sonnenRichtung");
    G.locKameraE = GetShaderLocation(G.einzeln, "kameraPos");
    G.locLeuchtenE = GetShaderLocation(G.einzeln, "leuchten");
    Vector3 sonne = Vector3Normalize({-0.45f, -1.0f, -0.35f});
    SetShaderValue(G.instanz, G.locSonneI, &sonne, SHADER_UNIFORM_VEC3);
    SetShaderValue(G.einzeln, G.locSonneE, &sonne, SHADER_UNIFORM_VEC3);

    // Modelle
    ModellLaden(M_KISTE, "assets/kiste.glb");
    ModellLaden(M_BODEN, "assets/boden.glb");
    ModellLaden(M_BODEN_WARN, "assets/boden_warnrand.glb");
    ModellLaden(M_WAND, "assets/wand.glb");
    ModellLaden(M_SAEULE, "assets/saeule.glb");
    ModellLaden(M_FIGUR, "assets/figur.glb");
    ModellLaden(M_HAMMER, "assets/hammer.glb");
    ModellLaden(M_BLASTER, "assets/blaster.glb");
    ModellLaden(M_PROJEKTIL, "assets/projektil.glb");
    ModellLaden(M_SILBER, "assets/silber.glb");
    ModellLaden(M_GOLD, "assets/gold.glb");
    const char *truemmerDateien[6] = {"assets/truemmer_planke_lang.glb", "assets/truemmer_planke_kurz.glb",
                                      "assets/truemmer_leiste.glb", "assets/truemmer_deckel.glb",
                                      "assets/truemmer_eckwinkel.glb", "assets/truemmer_splitter.glb"};
    for (int i = 0; i < 6; i++) ModellLaden(M_TRUEMMER[i], truemmerDateien[i]);

    // Sounds (synthetisch)
    S.sPling = SoundErzeugen(0.12f, [](float t, float u) {
        return (sinf(2 * PI * 1320 * t) * 0.6f + sinf(2 * PI * 2640 * t) * 0.25f) * expf(-u * 5.0f);
    }, 12);
    S.sKnacks = SoundErzeugen(0.22f, [](float t, float u) {
        static float tief = 0;
        float rausch = Zufall(-1, 1);
        tief += (rausch - tief) * 0.25f;
        return (tief * 1.6f + sinf(2 * PI * 95 * t) * 0.5f) * expf(-u * 6.0f);
    });
    S.sSchuss = SoundErzeugen(0.14f, [](float t, float u) {
        float f = 1100.0f - 800.0f * u;
        return (sinf(2 * PI * f * t) > 0 ? 0.35f : -0.35f) * (1.0f - u);
    });
    S.sSchwung = SoundErzeugen(0.16f, [](float, float u) {
        static float tief = 0;
        tief += (Zufall(-1, 1) - tief) * (0.05f + 0.2f * u);
        return tief * 2.0f * sinf(PI * u);
    });

    // Physik
    JPH::RegisterDefaultAllocator();
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
    S.temp = new JPH::TempAllocatorImpl(32 * 1024 * 1024);
    int threads = std::max(1, (int)std::thread::hardware_concurrency() - 1);
    S.jobs = new JPH::JobSystemThreadPool(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, threads);
    S.physik.Init(16384, 0, 65536, 32768, S.bpInterface, S.objVsBp, S.objPair);
    S.physik.SetGravity(JPH::Vec3(0, GRAVITATION, 0));
    S.kistenForm = new JPH::BoxShape(JPH::Vec3(KISTE_HALB, KISTE_H * 0.5f, KISTE_HALB), 0.03f);

    // Raum-Kollision: Boden + vier Waende
    StatischeBox({0, -0.5f, 0}, {RAUM_X + 2, 0.5f, RAUM_Z + 2});
    StatischeBox({0, WAND_H * 0.5f, -RAUM_Z - 0.5f}, {RAUM_X + 1, WAND_H, 0.5f});
    StatischeBox({0, WAND_H * 0.5f, RAUM_Z + 0.5f}, {RAUM_X + 1, WAND_H, 0.5f});
    StatischeBox({-RAUM_X - 0.5f, WAND_H * 0.5f, 0}, {0.5f, WAND_H, RAUM_Z + 1});
    StatischeBox({RAUM_X + 0.5f, WAND_H * 0.5f, 0}, {0.5f, WAND_H, RAUM_Z + 1});

    if (demoPhysik) S.modus = Modus::PHYSIK;
    if (demoFrames && !B.an) D.overlay = true;
    if (B.an) {
        B.bericht = fopen("crated_autotest.txt", "w");
        if (B.bericht) fprintf(B.bericht, "Crated Autotest (Bot spielt je %.0f s pro Kistenmodus)\n", B.phaseDauer);
    }
    LevelAufbauen();
    FigurErzeugen({0, 0.1f, 10.0f});
    S.blickGier = PI;   // Blick zur Kistenwand (-Z)
    S.figurGier = PI;

    Camera3D kamera{};
    kamera.up = {0, 1, 0};
    kamera.fovy = 60.0f;
    kamera.projection = CAMERA_PERSPECTIVE;

    if (B.an) BotPhaseStarten();
    float akku = 0.0f;
    const float SCHRITT = 1.0f / 60.0f;
    int frame = 0;

    while (!WindowShouldClose()) {
        float dt = std::min(GetFrameTime(), 0.05f);
        if (demoFrames) dt = demoSchnell ? SCHRITT * 0.4f : SCHRITT;   // --schnell: 150 FPS simulieren
        frame++;

        // Eingabe
        Eingabe in;
        if (IsKeyDown(KEY_W)) in.bewegung.y += 1;
        if (IsKeyDown(KEY_S)) in.bewegung.y -= 1;
        if (IsKeyDown(KEY_D)) in.bewegung.x += 1;
        if (IsKeyDown(KEY_A)) in.bewegung.x -= 1;
        // Tastendruecke merken, bis ein Simulationsschritt sie verarbeitet hat.
        // Sonst gehen sie bei mehr als 60 FPS verloren (Frame ohne Physikschritt).
        static bool merkSprung = false, merkSchlag = false;
        merkSprung |= IsKeyPressed(KEY_SPACE);
        merkSchlag |= IsMouseButtonPressed(MOUSE_BUTTON_LEFT) || IsKeyPressed(KEY_E);
        in.springen = merkSprung;
        in.schlagen = merkSchlag;
        in.schiessen = IsMouseButtonDown(MOUSE_BUTTON_RIGHT) || IsKeyDown(KEY_F);
        if (!demoFrames) {
            Vector2 md = GetMouseDelta();
            S.blickGier -= md.x * 0.0025f;
            S.blickNick = Clamp(S.blickNick + md.y * 0.0025f, -0.6f, 1.2f);
        } else if (B.an) {
            in = Eingabe{};
            merkSchlag = merkSprung = false;
            BotSteuern(in, dt);
        } else {
            // Demo: zur Wand laufen, schlagen, schiessen
            if ((demoSchnell ? frame * 0.4f : frame) < 95) in.bewegung.y = 1;
            int f = demoSchnell ? (int)(frame * 0.4f) : frame;
            if (f == 100 || f == 125) merkSchlag = in.schlagen = true;
            if (f > 140 && f < 175) in.schiessen = true;
            S.blickGier = PI + sinf(frame * 0.03f) * 0.3f;
            S.blickNick = 0.22f;
        }
        if (IsKeyPressed(KEY_TAB) || IsKeyPressed(KEY_R)) {
            if (IsKeyPressed(KEY_TAB)) S.modus = S.modus == Modus::FEST ? Modus::PHYSIK : Modus::FEST;
            LevelAufbauen();
        }

        if (IsKeyPressed(KEY_F3)) D.overlay = !D.overlay;
        double tLogik = GetTime();
        // Hitstop: Spielzeit steht kurz still, Eingaben bleiben gemerkt
        float simDt = dt;
        if (S.hitstop > 0.0f) {
            S.hitstop -= dt;
            simDt = 0.0f;
        }
        // Spiel-Logik (Figur, Truemmer, Pickups, feste Kisten) jeden Frame mit echter
        // Frame-Zeit -> fluessig bei jeder Bildrate; grosse Schritte werden geteilt.
        int teile = (int)ceilf(simDt / SCHRITT);
        for (int i = 0; i < teile; i++) {
            float t = simDt / teile;
            FigurAktualisieren(t, in);
            in.springen = in.schlagen = false;
            merkSprung = merkSchlag = false;
            if (S.modus == Modus::FEST) KistenFestAktualisieren(t);
            EffekteAktualisieren(t);
        }
        // Physik-Engine im festen 60-Hz-Takt, Darstellung dazwischen interpoliert
        double tPhysik = GetTime();
        D.logikMs = (tPhysik - tLogik) * 1000.0;
        akku += simDt;
        while (akku >= SCHRITT) {
            akku -= SCHRITT;
            S.physik.Update(SCHRITT, 1, S.temp, S.jobs);
            if (S.modus == Modus::PHYSIK) KistenPhysikLesen();
        }
        S.alpha = akku / SCHRITT;
        double tZeichnen = GetTime();
        D.physikMs = (tZeichnen - tPhysik) * 1000.0;

        // Kamera hinter der Figur, Kollision mit Waenden
        Vector3 fp = FigurPos();
        Vector3 ziel = Vector3Add(fp, {0, 1.7f, 0});
        Vector3 rechts = {-cosf(S.blickGier), 0, sinf(S.blickGier)};
        ziel = Vector3Add(ziel, Vector3Scale(rechts, -0.6f));   // ueber die Schulter
        Vector3 rueck = Vector3Scale(KameraVorwaerts(), -6.0f);
        float dist = 1.0f;
        {
            JPH::RRayCast strahl{JPH::RVec3(ziel.x, ziel.y, ziel.z), J(rueck)};
            JPH::RayCastResult treffer;
            if (S.physik.GetNarrowPhaseQuery().CastRay(strahl, treffer,
                    S.physik.GetDefaultBroadPhaseLayerFilter(Layers::BEWEGLICH),
                    S.physik.GetDefaultLayerFilter(Layers::BEWEGLICH)))
                dist = std::max(0.15f, treffer.mFraction - 0.05f);
        }
        kamera.position = Vector3Add(ziel, Vector3Scale(rueck, dist));
        kamera.target = Vector3Add(ziel, Vector3Scale(KameraVorwaerts(), 10.0f));
        if (S.kameraWackeln > 0.0f) {
            float w = S.kameraWackeln * 0.35f;
            kamera.position = Vector3Add(kamera.position, {Zufall(-w, w), Zufall(-w, w), Zufall(-w, w)});
        }
        SetShaderValue(G.instanz, G.locKameraI, &kamera.position, SHADER_UNIFORM_VEC3);
        SetShaderValue(G.einzeln, G.locKameraE, &kamera.position, SHADER_UNIFORM_VEC3);

        bool zeichnen = !B.an || frame % 4 == 0 || !B.schuss.empty();
        if (zeichnen) {
        BeginDrawing();
        ClearBackground(Color{48, 60, 100, 255});
        BeginMode3D(kamera);
        WeltZeichnen();
        EndMode3D();
        HudZeichnen(GetScreenWidth(), GetScreenHeight());
        DiagnoseZeichnen();
        D.zeichnenMs = (GetTime() - tZeichnen) * 1000.0;
        EndDrawing();
        }
        if (B.an) {
            if (zeichnen && !B.schuss.empty()) { TakeScreenshot(B.schuss.c_str()); B.schuss.clear(); }
            BotMessen();
            if (B.phase < 2 && fabsf(B.phaseZeit - B.phaseDauer * 0.5f) < 0.009f)
                BotScreenshot(B.phase == 0 ? "mitte_fest" : "mitte_physik");
            if (B.phaseZeit >= B.phaseDauer) {
                BotPhaseBericht();
                B.phase++;
                if (B.phase >= 2) break;
                BotPhaseStarten();
            }
        }

        // Frame-Zeit erfassen, Spitzen mit Kontext ins Log
        float frameMs = GetFrameTime() * 1000.0f;
        D.verlauf[D.pos] = frameMs;
        D.pos = (D.pos + 1) % 240;
        if (frame > 60) {
            D.alle.push_back(frameMs);
            if (frameMs > 20.0f) {
                D.spitzen++;
                LogZeile("SPITZE %.1f ms (Frame %d, t=%.1fs): Logik %.2f, Physik %.2f, Zeichnen %.2f ms | "
                         "zerstoert im Frame %d, aktive Bodies %u, Kisten %d, Truemmer %d, Pickups %d, Modus %s",
                         frameMs, frame, GetTime(), D.logikMs, D.physikMs, D.zeichnenMs, D.zerstoertImFrame,
                         S.physik.GetNumActiveBodies(JPH::EBodyType::RigidBody), (int)S.kisten.size(),
                         (int)S.truemmer.size(), (int)S.pickups.size(),
                         S.modus == Modus::FEST ? "fest" : "Physik");
            }
        }
        D.zerstoertImFrame = 0;

        // VSync-Pruefung: Frames 30..150 messen. Laeuft das Spiel deutlich schneller als
        // der Monitor, ignoriert der Treiber VSync -> dann per SetTargetFPS begrenzen.
        if (!demoFrames && frame >= 30 && frame <= 150) {
            static double summe = 0;
            summe += GetFrameTime();
            if (frame == 150) {
                int hz = GetMonitorRefreshRate(GetCurrentMonitor());
                if (hz < 30) hz = 144;
                double schnitt = summe / 121.0;
                bool vsyncAktiv = schnitt > 0.85 / hz;
                if (!vsyncAktiv) SetTargetFPS(hz);
                LogZeile("[CRATED] Monitor %d Hz, gemessen %.3f ms/Frame -> VSync %s%s", hz, schnitt * 1000.0,
                         vsyncAktiv ? "aktiv, kein FPS-Limit" : "wird ignoriert, FPS-Limit ",
                         vsyncAktiv ? "" : TextFormat("%d", hz));
            }
        }

        if (demoFrames && frame == demoFrames) {
            TakeScreenshot(demoDatei);
            break;
        }
    }

    // Statistik ins Log
    if (!D.alle.empty()) {
        std::vector<float> v = D.alle;
        std::sort(v.begin(), v.end());
        double summe = 0;
        for (float f : v) summe += f;
        LogZeile("STATISTIK: %d Frames, Schnitt %.2f ms (%.0f FPS), Median %.2f, 99%% %.2f, Max %.2f ms, "
                 "Spitzen > 20 ms: %d, Kisten zerstoert: %d",
                 (int)v.size(), summe / v.size(), 1000.0 * v.size() / summe, v[v.size() / 2],
                 v[(size_t)(v.size() * 0.99)], v.back(), D.spitzen, S.kistenZerstoert);
    }

    // Aufraeumen
    KistenEntfernenAlle();
    S.figur = nullptr;
    delete S.jobs;
    delete S.temp;
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
    CloseAudioDevice();
    CloseWindow();
    if (D.log) fclose(D.log);
    return 0;
}
