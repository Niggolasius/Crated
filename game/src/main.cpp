// Crated – Prototyp v4
// Runde Arena auf einem Felsplateau, ringsum eine belebte Welt (Wiesen, Stadt,
// Gleiter-Verkehr). Ein Frachtschiff kreist ueber der Arena und laesst Kisten
// regnen, anfangs wenige, dann immer mehr. Der Spieler haut sie mit einem
// uebergrossen Baseballschlaeger weg: getroffene Kisten fliegen und zerbrechen
// erst beim Aufprall (optional als Kettenreaktion). Silber/Gold kaufen Upgrades
// an Stationen direkt in der Arena. Spezialkisten: Weiss/Blau (absurd viel
// Waehrung) und Rainbow (2x2x2, mehrere Treffer, schaltet eine neue Waffe frei).

#include <Jolt/Jolt.h>
#include <Jolt/RegisterTypes.h>
#include <Jolt/Core/Factory.h>
#include <Jolt/Core/TempAllocator.h>
#include <Jolt/Core/JobSystemThreadPool.h>
#include <Jolt/Physics/PhysicsSettings.h>
#include <Jolt/Physics/PhysicsSystem.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/CylinderShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/ContactListener.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Character/CharacterVirtual.h>

#include "raylib.h"
#include "raymath.h"
#include "rlgl.h"

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// ---------------------------------------------------------------------------
// Konstanten
// ---------------------------------------------------------------------------
static const float KISTE_H = 0.86f;       // Hoehe der Kiste (Mesh: y 0..0.86)
static const float KISTE_HALB = 0.5f;     // halbe Breite des Colliders
static const float ARENA_R = 20.0f;       // Radius der Arena (Boden y = 0)
static const float LAUF_R = 18.6f;        // so weit darf die Figur (Gelaender)
static const float GRAVITATION = -18.0f;
static const int MAX_KISTEN = 700;        // Obergrenze gleichzeitig liegender Kisten
static const Vector3 STADT = {40.0f, -22.0f, 560.0f};   // Mitte der Metropole (Gleiterbahnen)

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

// Merkt neue Kontakte (laeuft in den Physik-Threads) -> Auswertung nach dem Schritt
struct Kontakt {
    JPH::BodyID a, b;
    JPH::uint64 udA, udB;
};
class KontaktListener final : public JPH::ContactListener {
public:
    std::mutex sperre;
    std::vector<Kontakt> neu;
    void OnContactAdded(const JPH::Body &b1, const JPH::Body &b2, const JPH::ContactManifold &,
                        JPH::ContactSettings &) override {
        JPH::uint64 u1 = b1.GetUserData(), u2 = b2.GetUserData();
        if (u1 == 0 && u2 == 0) return;
        std::lock_guard<std::mutex> l(sperre);
        neu.push_back({b1.GetID(), b2.GetID(), u1, u2});
    }
};

static JPH::Vec3 J(Vector3 v) { return JPH::Vec3(v.x, v.y, v.z); }
static Vector3 R(JPH::Vec3 v) { return {v.GetX(), v.GetY(), v.GetZ()}; }
static float Zufall(float a, float b) { return a + (b - a) * (float)rand() / (float)RAND_MAX; }
static float Horizontal(Vector3 p) { return sqrtf(p.x * p.x + p.z * p.z); }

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

// Tageslicht: warme Sonne, blauer Himmel, gruenlicher Boden; Dunst zum Horizont hin
static const char *FS_LICHT = R"(#version 330
in vec3 fragPosition; in vec2 fragTexCoord; in vec3 fragNormal;
uniform sampler2D texture0; uniform vec4 colDiffuse;
uniform vec3 sonnenRichtung; uniform vec3 kameraPos; uniform float leuchten;
out vec4 finalColor;
void main() {
    vec4 tex = texture(texture0, fragTexCoord) * colDiffuse;
    vec3 n = normalize(fragNormal);
    float diffus = max(dot(n, -sonnenRichtung), 0.0);
    vec3 himmel = vec3(0.72, 0.84, 1.0), boden = vec3(0.50, 0.52, 0.42);
    vec3 umgebung = mix(boden, himmel, n.y * 0.5 + 0.5);
    vec3 licht = umgebung * 0.62 + vec3(1.0, 0.96, 0.88) * diffus * 0.72;
    vec3 farbe = mix(tex.rgb * licht, tex.rgb * 1.15, leuchten);
    float d = length(kameraPos - fragPosition);
    float dunst = clamp((d - 250.0) / 2600.0, 0.0, 0.55);
    farbe = mix(farbe, vec3(0.71, 0.87, 1.0), dunst);
    finalColor = vec4(farbe, tex.a);
})";

// Himmel: Verlauf nach Blickhoehe (wie im abgenommenen Render)
static const char *FS_HIMMEL = R"(#version 330
in vec3 fragPosition; in vec2 fragTexCoord; in vec3 fragNormal;
uniform vec3 kameraPos;
out vec4 finalColor;
void main() {
    float h = normalize(fragPosition - kameraPos).y;
    vec3 horizont = vec3(0.71, 0.89, 1.0), mitte = vec3(0.42, 0.73, 0.97), zenit = vec3(0.16, 0.48, 0.92);
    vec3 c = h < 0.12 ? mix(horizont, mitte, clamp(h / 0.12, 0.0, 1.0))
                      : mix(mitte, zenit, clamp((h - 0.12) / 0.38, 0.0, 1.0));
    finalColor = vec4(c, 1.0);
})";

struct Modell {
    Model model{};
    Mesh *mesh = nullptr;
    Material matInstanz{};
    Material matEinzeln{};
    std::vector<Matrix> instanzen;   // pro Frame neu
    std::vector<Matrix> fest;        // statische Kulisse
    float leuchten = 0.0f;
};

struct Grafik {
    Shader instanz{}, einzeln{}, himmel{};
    int locSonneI = -1, locKameraI = -1, locLeuchtenI = -1;
    int locSonneE = -1, locKameraE = -1, locLeuchtenE = -1;
    int locKameraH = -1;
    Mesh himmelKugel{};
    Material himmelMat{};
};
static Grafik G;

static bool ModellLaden(Modell &m, const char *pfad) {
    if (!FileExists(pfad)) {
        TraceLog(LOG_ERROR, "Modell %s fehlt", pfad);
        return false;
    }
    m.model = LoadModel(pfad);
    if (m.model.meshCount < 1) {
        TraceLog(LOG_ERROR, "Modell %s ohne Mesh", pfad);
        return false;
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
    return true;
}

static void LeuchtenSetzen(float wert) {
    SetShaderValue(G.instanz, G.locLeuchtenI, &wert, SHADER_UNIFORM_FLOAT);
    SetShaderValue(G.einzeln, G.locLeuchtenE, &wert, SHADER_UNIFORM_FLOAT);
}

static void ListeZeichnen(Modell &m, const std::vector<Matrix> &liste, float leuchten) {
    if (liste.empty() || !m.mesh) return;
    LeuchtenSetzen(leuchten);
    const size_t BLOCK = 4096;
    for (size_t i = 0; i < liste.size(); i += BLOCK) {
        int n = (int)std::min(BLOCK, liste.size() - i);
        DrawMeshInstanced(*m.mesh, m.matInstanz, liste.data() + i, n);
    }
}

static void InstanzenZeichnen(Modell &m, float leuchten = 0.0f) {
    ListeZeichnen(m, m.instanzen, leuchten);
    m.instanzen.clear();
}

static void EinzelnZeichnen(Modell &m, Matrix transform, float leuchten = 0.0f) {
    if (!m.mesh) return;
    LeuchtenSetzen(leuchten);
    DrawMesh(*m.mesh, m.matEinzeln, transform);
}

// Transform: erst Offset im Modell, dann Skalierung, Rotation, dann Position
static Matrix Trafo(Vector3 pos, Quaternion rot, float skala = 1.0f, Vector3 offset = {0, 0, 0}) {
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
enum KistenTyp { K_NORMAL, K_WEISSBLAU, K_REGENBOGEN };

struct Kiste {
    KistenTyp typ = K_NORMAL;
    Vector3 pos{};          // Mittelpunkt
    Quaternion rot{0, 0, 0, 1};
    Vector3 vorPos{};       // Stand beim vorigen Physikschritt (Interpolation)
    Quaternion vorRot{0, 0, 0, 1};
    bool aktiv = false;
    float flug = -1.0f;     // >= 0: vom Schlaeger geschleudert, Sekunden seit Abschlag
    int leben = 1;          // Rainbow braucht mehrere Treffer
    float wackeln = 0.0f;   // Trefferfeedback (Rainbow)
    JPH::BodyID body;
};

struct Truemmer {
    int typ;
    Vector3 pos, vel;
    Quaternion rot;
    Vector3 achse;
    float drehung, leben, maxLeben, skala;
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

struct Flieger {   // Gleiter / Frachtschiff in der Kulisse
    int modell;
    Matrix start;
    Vector3 startPos;
    bool kreis;      // Bahn um die Stadt, sonst geradeaus
    float tempo;     // m/s
    float richtung;  // +1/-1 Umlaufsinn
    Vector3 vor;     // Flugrichtung (geradeaus)
};

enum Upgrade { U_WUCHT, U_GROESSE, U_TEMPO, U_MAGNET, U_ANZAHL };
static const char *UPGRADE_NAME[U_ANZAHL] = {"Wucht", "Schlaeger-Groesse", "Angriffstempo", "Magnet"};
static const char *UPGRADE_TEXT[U_ANZAHL] = {"Kisten fliegen 40 % weiter", "Schlaeger +30 % groesser",
                                             "+100 % Angriffstempo", "Sammelradius +50 %"};
static const int UPGRADE_MAX[U_ANZAHL] = {6, 5, 3, 4};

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
    KontaktListener kontakte;
    JPH::PhysicsSystem physik;
    JPH::Ref<JPH::CharacterVirtual> figur;
    JPH::RefConst<JPH::Shape> kistenForm, grossForm;

    std::vector<Kiste> kisten;
    std::vector<int> frei;          // wiederverwendbare Plaetze in kisten
    int kistenAktiv = 0;
    std::vector<Truemmer> truemmer;
    std::vector<Pickup> pickups;
    std::vector<Projektil> projektile;
    std::vector<Blitz> blitze;
    std::vector<Flieger> flieger;

    // Kistenregen
    float spielzeit = 0.0f;
    float regenAkku = 0.0f;
    float regenFaktor = 1.0f;       // +/-: Tempo
    bool gestapelt = false;         // 1: lose Kisten oder fertige Stapel
    bool kette = true;              // K: Kettenreaktion
    int abwuerfe = 0;
    bool ersteWeissblau = false, ersterRegenbogen = false;
    Vector3 schiffPos{0, 17, 0};
    float schiffGier = 0.0f;
    float klappe = 0.0f;            // Abwurf-Leuchten

    // Spieler
    float blickGier = 0.0f;         // Kamera-Yaw
    float blickNick = 0.32f;        // Kamera-Pitch
    float figurGier = 0.0f;         // Blickrichtung der Figur
    int schlagPhase = 0;            // 0 bereit, 1 ausholen, 2 schwingen, 3 nachziehen
    float schlagT = 0.0f;
    float aufladung = 0.0f;         // 0..1 (Halten beim Ausholen)
    bool schlagTraf = false;
    bool blaster = false;           // per Rainbow-Kiste freigeschaltet
    float schussCooldown = 0.0f;
    float rueckstoss = 0.0f;
    int stufe[U_ANZAHL] = {};

    // Wertung / UI
    int silber = 0, gold = 0;
    float silberPop = 0.0f, goldPop = 0.0f;
    int combo = 0;
    float comboTimer = 0.0f;
    int kistenZerstoert = 0;
    float kameraWackeln = 0.0f;
    std::string banner;
    float bannerZeit = 0.0f;
    int naheStation = -1;
    float kaufBlitz = 0.0f;
    // Statistik (Autotest)
    int schlaege = 0, schlaegeTreffer = 0, kettenBrueche = 0, geschleudert = 0;
    int pickupsGespawnt = 0, pickupsGesammelt = 0, kaeufe = 0;
    float hitstop = 0.0f;
    float alpha = 1.0f;             // Interpolation zwischen Physikschritten

    // Sounds
    SoundPool sPling, sKnacks, sSchuss, sSchwung, sKlatsch, sFanfare, sKauf;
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
    std::vector<float> alle;
};
static Diagnose D;
static void LogZeile(const char *fmt, ...);

// Modelle
static Modell M_KISTE, M_WEISSBLAU, M_REGENBOGEN, M_FIGUR, M_SCHLAEGER, M_BLASTER, M_PROJEKTIL,
    M_SILBER, M_GOLD, M_SCHIFF;
static Modell M_TRUEMMER[6];
enum { T_PLANKE_LANG, T_PLANKE_KURZ, T_LEISTE, T_DECKEL, T_ECKWINKEL, T_SPLITTER };
static std::map<std::string, Modell> KULISSE;   // Asset-Name -> Modell (Kulisse + Arena)
static std::vector<std::string> FLIEGER_NAMEN;  // Flieger::modell -> Asset-Name

// Upgrade-Stationen am Arenarand (hinter dem Startpunkt)
static Vector3 StationPos(int i) {
    float w = (150.0f + 20.0f * i) * DEG2RAD;
    return {16.3f * sinf(w), 0.0f, 16.3f * cosf(w)};
}

// Spielwerte aus den Upgrades
static float Wucht() { return 1.0f + 0.4f * S.stufe[U_WUCHT]; }
static float SchlaegerGroesse() { return 1.0f + 0.3f * S.stufe[U_GROESSE]; }
static float Tempo() { return 1.0f + 1.0f * S.stufe[U_TEMPO]; }
static float MagnetRadius() { return 8.0f * (1.0f + 0.5f * S.stufe[U_MAGNET]); }
static int Preis(int u) { return (int)(40.0f * powf(u == U_TEMPO ? 3.0f : 2.0f, (float)S.stufe[u]) * (u == U_TEMPO ? 2.0f : 1.0f)); }
static int Vermoegen() { return S.silber + 10 * S.gold; }

static void Banner(const std::string &text, float dauer = 2.5f) {
    S.banner = text;
    S.bannerZeit = dauer;
}

// ---------------------------------------------------------------------------
// Kulisse laden (Layout aus Blender: assets/kulisse.txt)
// ---------------------------------------------------------------------------
static std::string GlbName(const std::string &typ) {
    if (typ == "boden_platte") return "boden";
    if (typ == "plattform_gelaender") return "gelaender";
    if (typ == "plattform_rand") return "rand";
    return typ;
}

static void KulisseLaden() {
    char *text = LoadFileText("assets/kulisse.txt");
    if (!text) {
        TraceLog(LOG_ERROR, "assets/kulisse.txt fehlt");
        return;
    }
    std::vector<std::string> &namen = FLIEGER_NAMEN;
    char *zeile = text;
    int anzahl = 0;
    while (zeile && *zeile) {
        char *ende = strchr(zeile, '\n');
        if (ende) *ende = 0;
        if (zeile[0] != '#' && zeile[0]) {
            char name[64];
            float w[12];
            if (sscanf(zeile, "%63s %f %f %f %f %f %f %f %f %f %f %f %f", name, &w[0], &w[1], &w[2], &w[3],
                       &w[4], &w[5], &w[6], &w[7], &w[8], &w[9], &w[10], &w[11]) == 13) {
                std::string typ = name;
                Modell &m = KULISSE[typ];
                if (!m.mesh) {
                    ModellLaden(m, TextFormat("assets/%s.glb", GlbName(typ).c_str()));
                    if (typ.rfind("wolke_", 0) == 0) m.leuchten = 0.85f;
                }
                // raylib-Matrix: m0 m4 m8 m12 = erste Zeile
                Matrix mx = {w[0], w[1], w[2], w[3], w[4], w[5], w[6], w[7], w[8], w[9], w[10], w[11], 0, 0, 0, 1};
                bool fliegt = typ.rfind("gleiter_", 0) == 0 || typ == "frachtschiff";
                if (!fliegt) {
                    m.fest.push_back(mx);
                } else {
                    Flieger f;
                    f.modell = (int)(std::find(namen.begin(), namen.end(), typ) - namen.begin());
                    if (f.modell == (int)namen.size()) namen.push_back(typ);
                    f.start = mx;
                    f.startPos = {w[3], w[7], w[11]};
                    f.vor = Vector3Normalize({w[2], 0, w[10]});   // Modell-Front +Z
                    f.kreis = typ != "frachtschiff" &&
                              Vector3Distance({f.startPos.x, 0, f.startPos.z}, {STADT.x, 0, STADT.z}) < 380.0f;
                    f.tempo = typ == "frachtschiff" ? 9.0f : Zufall(22.0f, 40.0f);
                    Vector3 radial = Vector3Subtract({f.startPos.x, 0, f.startPos.z}, {STADT.x, 0, STADT.z});
                    f.richtung = (radial.z * f.vor.x - radial.x * f.vor.z) > 0 ? 1.0f : -1.0f;
                    S.flieger.push_back(f);
                }
                anzahl++;
            }
        }
        zeile = ende ? ende + 1 : nullptr;
    }
    UnloadFileText(text);
    TraceLog(LOG_INFO, "Kulisse: %d Instanzen, %d Modelle, %d Flieger", anzahl, (int)KULISSE.size(),
             (int)S.flieger.size());
}

static void FliegerZeichnen(float zeit) {
    for (const Flieger &f : S.flieger) {
        Modell &m = KULISSE[FLIEGER_NAMEN[f.modell]];
        Matrix mx;
        if (f.kreis) {
            float r = Vector3Distance({f.startPos.x, 0, f.startPos.z}, {STADT.x, 0, STADT.z});
            float w = f.richtung * f.tempo / std::max(r, 30.0f) * zeit;
            mx = MatrixMultiply(f.start, MatrixTranslate(-STADT.x, 0, -STADT.z));
            mx = MatrixMultiply(mx, MatrixRotateY(w));
            mx = MatrixMultiply(mx, MatrixTranslate(STADT.x, 0, STADT.z));
        } else {
            // geradeaus, am Rand der Welt (r 1000) auf die Gegenseite springen
            Vector3 p = Vector3Add(f.startPos, Vector3Scale(f.vor, f.tempo * zeit));
            float strecke = 2000.0f;
            float s = Vector3DotProduct(Vector3Subtract(p, {0, p.y, 0}), f.vor);
            float verschoben = fmodf(s + 1000.0f, strecke);
            if (verschoben < 0) verschoben += strecke;
            p = Vector3Add(p, Vector3Scale(f.vor, verschoben - 1000.0f - s));
            mx = f.start;
            mx.m12 = p.x;
            mx.m13 = p.y;
            mx.m14 = p.z;
        }
        m.instanzen.push_back(mx);
    }
    for (auto &kv : KULISSE)
        if (!kv.second.instanzen.empty()) InstanzenZeichnen(kv.second, 0.0f);
}

// ---------------------------------------------------------------------------
// Kisten
// ---------------------------------------------------------------------------
static int KisteErzeugen(KistenTyp typ, Vector3 mitte, Quaternion rot, Vector3 vel) {
    int i;
    if (!S.frei.empty()) {
        i = S.frei.back();
        S.frei.pop_back();
    } else {
        i = (int)S.kisten.size();
        S.kisten.emplace_back();
    }
    Kiste &k = S.kisten[i];
    k = Kiste{};
    k.typ = typ;
    k.pos = k.vorPos = mitte;
    k.rot = k.vorRot = rot;
    k.aktiv = true;
    k.leben = typ == K_REGENBOGEN ? 5 : 1;

    JPH::BodyInterface &bi = S.physik.GetBodyInterface();
    JPH::BodyCreationSettings bcs(typ == K_REGENBOGEN ? S.grossForm : S.kistenForm,
                                  JPH::RVec3(mitte.x, mitte.y, mitte.z), JPH::Quat(rot.x, rot.y, rot.z, rot.w),
                                  JPH::EMotionType::Dynamic, Layers::BEWEGLICH);
    bcs.mFriction = 0.7f;
    bcs.mRestitution = 0.05f;
    bcs.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
    bcs.mMassPropertiesOverride.mMass = typ == K_REGENBOGEN ? 160.0f : 20.0f;
    bcs.mLinearVelocity = J(vel);
    bcs.mUserData = (JPH::uint64)(i + 1);
    k.body = bi.CreateAndAddBody(bcs, JPH::EActivation::Activate);
    S.kistenAktiv++;
    return i;
}

static void KisteEntfernen(int i) {
    Kiste &k = S.kisten[i];
    if (!k.aktiv) return;
    k.aktiv = false;
    JPH::BodyInterface &bi = S.physik.GetBodyInterface();
    bi.RemoveBody(k.body);
    bi.DestroyBody(k.body);
    S.frei.push_back(i);
    S.kistenAktiv--;
}

static void AlleKistenEntfernen() {
    for (int i = 0; i < (int)S.kisten.size(); i++) KisteEntfernen(i);
    S.kisten.clear();
    S.frei.clear();
    S.kistenAktiv = 0;
}

static float KistenHalbHoehe(const Kiste &k) { return KISTE_H * 0.5f * (k.typ == K_REGENBOGEN ? 2.0f : 1.0f); }

// ---------------------------------------------------------------------------
// Zerstoerung
// ---------------------------------------------------------------------------
static void PickupsSpawnen(Vector3 pos, Vector3 schub, int silber, int gold, float wurf = 1.0f) {
    for (int i = 0; i < silber + gold; i++) {
        Pickup p;
        p.gold = i >= silber;
        p.pos = Vector3Add(pos, {Zufall(-0.2f, 0.2f), 0.1f, Zufall(-0.2f, 0.2f)});
        float w = Zufall(0, 2 * PI);
        float v = Zufall(1.5f, 3.5f) * wurf;
        p.vel = {cosf(w) * v + schub.x * 1.5f, Zufall(5.0f, 8.0f) * (0.8f + 0.2f * wurf), sinf(w) * v + schub.z * 1.5f};
        p.drehung = Zufall(0, 2 * PI);
        S.pickups.push_back(p);
        S.pickupsGespawnt++;
    }
}

static void TruemmerSpawnen(Vector3 pos, Vector3 schub, float skala, int mal) {
    static const int plan[] = {T_PLANKE_LANG, T_PLANKE_LANG, T_PLANKE_KURZ, T_PLANKE_KURZ, T_PLANKE_KURZ,
                               T_LEISTE, T_LEISTE, T_DECKEL, T_ECKWINKEL, T_ECKWINKEL,
                               T_SPLITTER, T_SPLITTER, T_SPLITTER, T_SPLITTER};
    for (int n = 0; n < mal; n++)
        for (int typ : plan) {
            Truemmer t;
            t.typ = typ;
            Vector3 off = {Zufall(-0.4f, 0.4f) * skala, Zufall(-0.3f, 0.35f) * skala, Zufall(-0.4f, 0.4f) * skala};
            t.pos = Vector3Add(pos, off);
            Vector3 raus = Vector3Normalize(Vector3Add(off, {0, 0.35f, 0}));
            float tempo = Zufall(3.0f, 7.5f) * (typ == T_SPLITTER ? 1.3f : 1.0f);
            t.vel = Vector3Add(Vector3Scale(raus, tempo), Vector3Scale(schub, 0.35f));
            t.vel.y += Zufall(2.0f, 4.5f);
            t.rot = QuaternionFromEuler(Zufall(0, 6), Zufall(0, 6), Zufall(0, 6));
            t.achse = Vector3Normalize({Zufall(-1, 1), Zufall(-1, 1), Zufall(-1, 1)});
            t.drehung = Zufall(6.0f, 16.0f);
            t.maxLeben = t.leben = Zufall(1.4f, 2.2f);
            t.skala = skala > 1.5f ? 1.6f : 1.0f;
            S.truemmer.push_back(t);
        }
}

static void Freischalten() {
    if (!S.blaster) {
        S.blaster = true;
        Banner("NEUE WAFFE: BLASTER!  (Rechtsklick)", 4.0f);
    } else {
        // weitere Rainbow-Kisten: Gratis-Upgrade
        int u = rand() % U_ANZAHL;
        if (S.stufe[u] < UPGRADE_MAX[u]) S.stufe[u]++;
        Banner(TextFormat("RAINBOW-BONUS: %s Stufe %d!", UPGRADE_NAME[u], S.stufe[u]), 3.5f);
    }
    S.sFanfare.Spielen(1.0f, 0.9f);
}

// Kiste zerbricht: Truemmer, Pickups, Effekte. pickups=false (ins Leere gefallen)
static void KisteZerbrechen(int index, Vector3 schub, const char *quelle, bool beute = true) {
    Kiste &k = S.kisten[index];
    if (!k.aktiv) return;
    Vector3 pos = k.pos;
    KistenTyp typ = k.typ;
    KisteEntfernen(index);
    S.kistenZerstoert++;
    D.zerstoertImFrame++;
    if (!beute) return;

    float gross = typ == K_REGENBOGEN ? 2.0f : 1.0f;
    TruemmerSpawnen(pos, schub, gross, typ == K_REGENBOGEN ? 3 : 1);
    int silber = 4 + rand() % 4, gold = Zufall(0, 1) < 0.15f ? 1 : 0;
    if (typ == K_WEISSBLAU) {
        silber = 70 + rand() % 30;
        gold = 12 + rand() % 6;
        Banner("WEISS/BLAU-KISTE!  JACKPOT!", 2.5f);
        S.sFanfare.Spielen(1.25f, 0.8f);
    } else if (typ == K_REGENBOGEN) {
        silber = 40;
        gold = 8;
        Freischalten();
    }
    PickupsSpawnen(pos, Vector3Scale(Vector3Normalize(schub), 0.5f), silber, gold, typ == K_NORMAL ? 1.0f : 1.8f);
    S.blitze.push_back({pos, 0.0f, typ == K_NORMAL ? 0.18f : 0.4f, 1.1f * gross * (typ == K_NORMAL ? 1.0f : 1.8f),
                        typ == K_WEISSBLAU ? Color{160, 220, 255, 255} : Color{255, 220, 150, 255}});
    S.sKnacks.Spielen(Zufall(0.85f, 1.15f) / gross, 0.8f);
    S.kameraWackeln = std::max(S.kameraWackeln, typ == K_NORMAL ? 0.08f : 0.3f);
    LogZeile("[CRATED] t=%.2f BRUCH quelle=%s typ=%d pos=(%.1f %.1f %.1f) silber=%d gold=%d", GetTime(), quelle,
             (int)typ, pos.x, pos.y, pos.z, silber, gold);

    // Nachbarn aufwecken, damit Stapel nachrutschen
    JPH::Vec3 p = J(pos);
    JPH::AABox box(p - JPH::Vec3(1.5f, 0.8f, 1.5f), p + JPH::Vec3(1.5f, 10.0f, 1.5f));
    S.physik.GetBodyInterface().ActivateBodiesInAABox(box, JPH::BroadPhaseLayerFilter(), JPH::ObjectLayerFilter());
}

// Kiste wegschleudern (Schlaeger oder Kettenreaktion)
static void KisteSchleudern(int index, Vector3 vel) {
    Kiste &k = S.kisten[index];
    JPH::BodyInterface &bi = S.physik.GetBodyInterface();
    bi.SetLinearVelocity(k.body, J(vel));
    bi.SetAngularVelocity(k.body, JPH::Vec3(Zufall(-14, 14), Zufall(-14, 14), Zufall(-14, 14)));
    bi.ActivateBody(k.body);
    k.flug = 0.0f;
    S.geschleudert++;
}

static int KisteVonKontakt(JPH::uint64 ud, JPH::BodyID id) {
    if (ud == 0) return -1;
    int i = (int)ud - 1;
    if (i < 0 || i >= (int)S.kisten.size() || !S.kisten[i].aktiv || S.kisten[i].body != id) return -1;
    return i;
}

// Neue Kontakte auswerten: geschleuderte Kisten zerbrechen beim Aufprall
static void KontakteAuswerten() {
    std::vector<Kontakt> liste;
    {
        std::lock_guard<std::mutex> l(S.kontakte.sperre);
        liste.swap(S.kontakte.neu);
    }
    int ketten = 0;
    JPH::BodyInterface &bi = S.physik.GetBodyInterface();
    for (const Kontakt &c : liste) {
        int a = KisteVonKontakt(c.udA, c.a), b = KisteVonKontakt(c.udB, c.b);
        for (int seite = 0; seite < 2; seite++) {
            int flieger = seite == 0 ? a : b, ziel = seite == 0 ? b : a;
            if (flieger < 0 || !S.kisten[flieger].aktiv) continue;
            Kiste &f = S.kisten[flieger];
            if (f.flug < 0.06f) continue;   // nicht geschleudert oder gerade erst abgeschlagen
            Vector3 v = R(bi.GetLinearVelocity(f.body));
            float tempo = Vector3Length(v);
            // Kettenreaktion: getroffene Kiste fliegt mit Restschwung weiter
            if (ziel >= 0 && S.kisten[ziel].aktiv && S.kisten[ziel].flug < 0.0f && S.kette && ketten < 40) {
                Kiste &z = S.kisten[ziel];
                if (z.typ == K_REGENBOGEN) {
                    z.wackeln = 1.0f;
                } else if (tempo > 7.0f) {
                    KisteSchleudern(ziel, Vector3Add(Vector3Scale(v, 0.7f), {0, 2.5f, 0}));
                    S.kettenBrueche++;
                    ketten++;
                } else {
                    KisteZerbrechen(ziel, v, "Kette");
                    S.kettenBrueche++;
                    ketten++;
                }
            }
            if (f.typ == K_REGENBOGEN) continue;
            KisteZerbrechen(flieger, v, "Aufprall");
        }
    }
}

// ---------------------------------------------------------------------------
// Kistenregen aus dem Frachtschiff
// ---------------------------------------------------------------------------
static float RegenRate() {   // Kisten pro Sekunde
    return std::min(0.6f + 0.05f * S.spielzeit, 8.0f) * S.regenFaktor;
}

static void Abwurf() {
    Vector3 klappe = Vector3Add(S.schiffPos, {0, -2.4f, 0});
    Quaternion rot = QuaternionFromAxisAngle({0, 1, 0}, S.schiffGier);
    Vector3 vel = {Zufall(-1, 1), -3.0f, Zufall(-1, 1)};
    S.abwuerfe++;
    S.klappe = 1.0f;
    // Spezialkisten: die erste Weiss/Blau nach ~12 s, der erste Rainbow nach ~30 s, danach selten
    bool regenbogenDa = false;
    for (const Kiste &k : S.kisten) regenbogenDa |= k.aktiv && k.typ == K_REGENBOGEN;
    if (!regenbogenDa && ((!S.ersterRegenbogen && S.spielzeit > 30.0f) || Zufall(0, 1) < 0.006f)) {
        S.ersterRegenbogen = true;
        KisteErzeugen(K_REGENBOGEN, Vector3Add(klappe, {0, -2.0f, 0}), rot, vel);
        return;
    }
    if ((!S.ersteWeissblau && S.spielzeit > 12.0f) || Zufall(0, 1) < 0.025f) {
        S.ersteWeissblau = true;
        KisteErzeugen(K_WEISSBLAU, Vector3Add(klappe, {0, -1.0f, 0}), rot, vel);
        return;
    }
    if (!S.gestapelt) {
        Quaternion r = QuaternionFromEuler(Zufall(-0.4f, 0.4f), Zufall(0, 6.28f), Zufall(-0.4f, 0.4f));
        KisteErzeugen(K_NORMAL, Vector3Add(klappe, {0, -1.0f, 0}), r, vel);
    } else {
        // fertiger Stapel, faellt als Block und landet gerade
        int nx = 2 + rand() % 2, nz = 1 + rand() % 2, ny = 2 + rand() % 2;
        vel = {0, -2.0f, 0};
        for (int ix = 0; ix < nx; ix++)
            for (int iz = 0; iz < nz; iz++)
                for (int iy = 0; iy < ny; iy++) {
                    Vector3 lokal = {(ix - (nx - 1) * 0.5f) * 1.02f, -1.2f - (ny - 1 - iy) * (KISTE_H + 0.01f),
                                     (iz - (nz - 1) * 0.5f) * 1.02f};
                    Vector3 p = Vector3Add(klappe, Vector3RotateByQuaternion(lokal, rot));
                    KisteErzeugen(K_NORMAL, p, rot, vel);
                }
    }
}

static void SchiffAktualisieren(float dt) {
    // langsame Kreisbahn ueber der Arena, Bug in Flugrichtung
    float w = S.spielzeit * 0.16f;
    S.schiffPos = {cosf(w) * 7.0f, 17.0f + sinf(S.spielzeit * 0.7f) * 0.4f, sinf(w) * 7.0f};
    Vector3 tangente = {-sinf(w), 0, cosf(w)};
    S.schiffGier = atan2f(tangente.x, tangente.z);
    S.klappe = std::max(0.0f, S.klappe - dt * 3.0f);

    if (S.kistenAktiv >= MAX_KISTEN) return;
    S.regenAkku += RegenRate() * dt;
    float preis = S.gestapelt ? 5.0f : 1.0f;   // ein Stapel zaehlt wie ~5 Kisten
    while (S.regenAkku >= preis && S.kistenAktiv < MAX_KISTEN) {
        S.regenAkku -= preis;
        Abwurf();
    }
}

static void Neustart() {
    AlleKistenEntfernen();
    S.truemmer.clear();
    S.pickups.clear();
    S.projektile.clear();
    S.spielzeit = 0.0f;
    S.regenAkku = 0.0f;
    S.ersteWeissblau = S.ersterRegenbogen = false;
    // ein paar Kisten zum Start, damit man sofort schlagen kann
    for (int i = 0; i < 14; i++) {
        float w = Zufall(0, 2 * PI), r = Zufall(4.0f, 12.0f);
        KisteErzeugen(K_NORMAL, {cosf(w) * r, KISTE_H * 0.5f + 0.01f, sinf(w) * r},
                      QuaternionFromAxisAngle({0, 1, 0}, Zufall(0, 6.28f)), {0, 0, 0});
    }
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
    s->mShape = JPH::RotatedTranslatedShapeSettings(JPH::Vec3(0, 0.5f * zylinder + radius, 0), JPH::Quat::sIdentity(),
                                                    new JPH::CapsuleShape(0.5f * zylinder, radius))
                    .Create()
                    .Get();
    s->mMass = 80.0f;
    s->mMaxStrength = 900.0f;
    s->mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -radius);
    S.figur = new JPH::CharacterVirtual(s, JPH::RVec3(start.x, start.y, start.z), JPH::Quat::sIdentity(), 0,
                                        &S.physik);
}

static Vector3 KameraVorwaerts() {
    return {sinf(S.blickGier) * cosf(S.blickNick), -sinf(S.blickNick), cosf(S.blickGier) * cosf(S.blickNick)};
}

struct Eingabe {
    Vector2 bewegung{0, 0};
    bool springen = false;
    bool schlagDruck = false;   // gedrueckt (gemerkt bis verarbeitet)
    bool schlagHalten = false;  // Taste gehalten (Aufladen)
    bool schiessen = false;
    bool kaufen = false;
};

static bool Kaufen(int u) {
    if (S.stufe[u] >= UPGRADE_MAX[u]) {
        Banner(TextFormat("%s ist schon maximal!", UPGRADE_NAME[u]), 1.5f);
        return false;
    }
    int preis = Preis(u);
    if (Vermoegen() < preis) {
        Banner(TextFormat("Zu wenig Silber: %d von %d", Vermoegen(), preis), 1.5f);
        return false;
    }
    // erst Silber, dann Gold (1 Gold = 10 Silber) aufbrauchen
    int rest = preis;
    int ausSilber = std::min(rest, S.silber);
    S.silber -= ausSilber;
    rest -= ausSilber;
    if (rest > 0) {
        int goldNoetig = (rest + 9) / 10;
        S.gold -= goldNoetig;
        S.silber += goldNoetig * 10 - rest;
    }
    S.stufe[u]++;
    S.kaeufe++;
    S.kaufBlitz = 1.0f;
    S.sKauf.Spielen(1.0f, 0.8f);
    Banner(TextFormat("%s Stufe %d!", UPGRADE_NAME[u], S.stufe[u]), 2.0f);
    LogZeile("[CRATED] t=%.2f KAUF %s stufe=%d preis=%d", GetTime(), UPGRADE_NAME[u], S.stufe[u], preis);
    return true;
}

// Schlag-Dauern (werden durch Angriffstempo geteilt)
static const float AUSHOLEN = 0.10f, SCHWINGEN = 0.15f, NACHZIEHEN = 0.24f, AUFLADEN_MAX = 0.55f;

static void SchlagAusfuehren() {
    Vector3 fp = FigurPos();
    Vector3 vorF = {sinf(S.figurGier), 0, cosf(S.figurGier)};
    float groesse = SchlaegerGroesse();
    float reichweite = 0.7f + 2.1f * groesse;
    float kraft = 1.0f + S.aufladung;   // voll aufgeladen: doppelte Wucht
    std::vector<std::pair<float, int>> treffer;
    for (int i = 0; i < (int)S.kisten.size(); i++) {
        const Kiste &k = S.kisten[i];
        if (!k.aktiv) continue;
        float halb = k.typ == K_REGENBOGEN ? 1.0f : 0.5f;
        if (k.pos.y - KistenHalbHoehe(k) > fp.y + 1.0f + 1.4f * groesse || k.pos.y + KistenHalbHoehe(k) < fp.y - 0.3f)
            continue;
        Vector3 d = {k.pos.x - fp.x, 0, k.pos.z - fp.z};
        float dist = Vector3Length(d);
        if (dist - halb > reichweite) continue;
        float winkel = dist > 0.01f ? acosf(Clamp(Vector3DotProduct(Vector3Scale(d, 1.0f / dist), vorF), -1, 1)) : 0;
        if (winkel > 1.45f && dist > 1.0f) continue;   // Halbkreis vor der Figur
        treffer.push_back({dist, i});
    }
    std::sort(treffer.begin(), treffer.end());
    int getroffen = 0;
    Vector3 links = {vorF.z, 0, -vorF.x};   // Schwungrichtung (von rechts nach links)
    for (auto &t : treffer) {
        if (getroffen >= 14) break;
        Kiste &k = S.kisten[t.second];
        Vector3 d = Vector3Normalize({k.pos.x - fp.x, 0, k.pos.z - fp.z});
        Vector3 richtung = Vector3Normalize(Vector3Add(Vector3Scale(d, 0.75f), Vector3Add(Vector3Scale(vorF, 0.5f), Vector3Scale(links, 0.25f))));
        if (k.typ == K_REGENBOGEN) {
            k.leben--;
            k.wackeln = 1.0f;
            S.blitze.push_back({k.pos, 0.0f, 0.2f, 1.6f, Color{255, 140, 230, 255}});
            if (k.leben <= 0) KisteZerbrechen(t.second, Vector3Scale(richtung, 8.0f), "Schlaeger");
            else {
                S.physik.GetBodyInterface().AddImpulse(k.body, J(Vector3Scale(Vector3Add(richtung, {0, 0.4f, 0}), 450.0f * kraft)));
                Banner(TextFormat("Rainbow-Kiste: noch %d Treffer", k.leben), 1.2f);
            }
        } else {
            float tempo = (13.0f + 7.0f * S.aufladung) * Wucht();
            Vector3 v = Vector3Add(Vector3Scale(richtung, tempo), {0, 3.5f + 2.5f * S.aufladung, 0});
            KisteSchleudern(t.second, v);
        }
        getroffen++;
    }
    // Druckwelle schubst die Nachbarn
    JPH::BodyInterface &bi = S.physik.GetBodyInterface();
    for (Kiste &k : S.kisten) {
        if (!k.aktiv || k.flug >= 0.0f) continue;
        float d = Vector3Distance(k.pos, Vector3Add(fp, Vector3Scale(vorF, reichweite * 0.6f)));
        if (d < reichweite + 1.0f) {
            Vector3 r = Vector3Normalize(Vector3Add(Vector3Subtract(k.pos, fp), {0, 0.4f, 0}));
            bi.AddImpulse(k.body, J(Vector3Scale(r, 35.0f * kraft * (reichweite + 1.0f - d))));
        }
    }
    S.schlaege++;
    if (getroffen) {
        S.schlaegeTreffer++;
        S.kameraWackeln = std::max(S.kameraWackeln, 0.14f + 0.12f * S.aufladung);
        S.hitstop = 0.045f + 0.04f * S.aufladung;
        S.sKlatsch.Spielen(Zufall(0.9f, 1.05f) - 0.15f * S.aufladung, 1.0f);
    }
    LogZeile("[CRATED] t=%.2f SCHLAG treffer=%d aufladung=%.2f reichweite=%.1f", GetTime(), getroffen, S.aufladung,
             reichweite);
}

static void FigurAktualisieren(float dt, const Eingabe &in) {
    Vector3 vor = {sinf(S.blickGier), 0, cosf(S.blickGier)};
    Vector3 rechts = {-vor.z, 0, vor.x};
    Vector3 wunsch = Vector3Add(Vector3Scale(vor, in.bewegung.y), Vector3Scale(rechts, in.bewegung.x));
    if (Vector3Length(wunsch) > 1.0f) wunsch = Vector3Normalize(wunsch);
    float tempo = S.schlagPhase == 1 ? 4.5f : 8.0f;   // beim Ausholen langsamer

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
                            S.physik.GetDefaultLayerFilter(Layers::BEWEGLICH), JPH::BodyFilter(), JPH::ShapeFilter(),
                            *S.temp);
    // Gelaender: Figur bleibt in der Arena
    Vector3 fp = FigurPos();
    float r = Horizontal(fp);
    if (r > LAUF_R) {
        fp.x *= LAUF_R / r;
        fp.z *= LAUF_R / r;
        S.figur->SetPosition(JPH::RVec3(fp.x, std::max(fp.y, 0.0f), fp.z));
    }
    if (fp.y < -5.0f) S.figur->SetPosition(JPH::RVec3(0, 1.0f, -10.0f));

    // Blickrichtung der Figur
    float ziel = S.figurGier;
    if (S.schussCooldown > 0.0f || in.schiessen || S.schlagPhase == 1) ziel = S.blickGier;
    else if (S.schlagPhase == 0 && Vector3Length(wunsch) > 0.1f) ziel = atan2f(wunsch.x, wunsch.z);
    float diff = remainderf(ziel - S.figurGier, 2 * PI);
    S.figurGier += diff * (1.0f - expf(-16.0f * dt));

    // Schlaeger: Druecken = ausholen, Halten = aufladen, Loslassen = Schlag
    float tf = Tempo();
    if (in.schlagDruck && S.schlagPhase == 0) {
        S.schlagPhase = 1;
        S.schlagT = 0.0f;
        S.aufladung = 0.0f;
        S.figurGier = S.blickGier;
    }
    if (S.schlagPhase == 1) {
        S.schlagT += dt;
        if (in.schlagHalten && S.schlagT > AUSHOLEN / tf)
            S.aufladung = std::min(1.0f, (S.schlagT - AUSHOLEN / tf) / AUFLADEN_MAX);
        if (S.schlagT >= AUSHOLEN / tf && (!in.schlagHalten || S.aufladung >= 1.0f)) {
            S.schlagPhase = 2;
            S.schlagT = 0.0f;
            S.schlagTraf = false;
            S.sSchwung.Spielen(Zufall(0.9f, 1.1f) - 0.2f * S.aufladung, 0.7f);
        }
    } else if (S.schlagPhase == 2) {
        S.schlagT += dt;
        if (!S.schlagTraf && S.schlagT >= SCHWINGEN / tf * 0.45f) {
            S.schlagTraf = true;
            SchlagAusfuehren();
        }
        if (S.schlagT >= SCHWINGEN / tf) {
            S.schlagPhase = 3;
            S.schlagT = 0.0f;
        }
    } else if (S.schlagPhase == 3) {
        S.schlagT += dt;
        if (S.schlagT >= NACHZIEHEN / tf) S.schlagPhase = 0;
    }

    // Blaster (nach Rainbow-Kiste)
    S.schussCooldown = std::max(0.0f, S.schussCooldown - dt);
    S.rueckstoss = std::max(0.0f, S.rueckstoss - dt * 6.0f);
    if (S.blaster && in.schiessen && S.schussCooldown <= 0.0f) {
        S.schussCooldown = 0.11f;
        S.rueckstoss = 1.0f;
        Vector3 vorF = {sinf(S.figurGier), 0, cosf(S.figurGier)};
        Vector3 linksF = {vorF.z, 0, -vorF.x};
        Vector3 muendung = Vector3Add(fp, Vector3Add(Vector3Add(Vector3Scale(vorF, 0.75f), Vector3Scale(linksF, 0.45f)), {0, 1.0f, 0}));
        Vector3 kamVor = KameraVorwaerts();
        Vector3 kamPos = Vector3Add(Vector3Add(fp, {0, 2.0f, 0}), Vector3Scale(kamVor, -7.5f));
        JPH::RRayCast strahl{JPH::RVec3(kamPos.x, kamPos.y, kamPos.z), J(Vector3Scale(kamVor, 120.0f))};
        JPH::RayCastResult treffer;
        Vector3 zielPunkt = Vector3Add(kamPos, Vector3Scale(kamVor, 120.0f));
        if (S.physik.GetNarrowPhaseQuery().CastRay(strahl, treffer))
            zielPunkt = Vector3Add(kamPos, Vector3Scale(kamVor, 120.0f * treffer.mFraction));
        Vector3 dir = Vector3Normalize(Vector3Subtract(zielPunkt, muendung));
        S.projektile.push_back({muendung, dir, 2.5f});
        S.blitze.push_back({muendung, 0.0f, 0.06f, 0.25f, Color{140, 255, 110, 255}});
        S.sSchuss.Spielen(Zufall(0.95f, 1.05f), 0.45f);
    }

    // Upgrade-Stationen
    S.naheStation = -1;
    for (int i = 0; i < U_ANZAHL; i++)
        if (Vector3Distance({fp.x, 0, fp.z}, StationPos(i)) < 2.2f) S.naheStation = i;
    if (in.kaufen && S.naheStation >= 0) Kaufen(S.naheStation);
}

// ---------------------------------------------------------------------------
// Simulation der Effekte
// ---------------------------------------------------------------------------
static void KistenPhysikLesen(float dt) {
    JPH::BodyInterface &bi = S.physik.GetBodyInterfaceNoLock();
    for (int i = 0; i < (int)S.kisten.size(); i++) {
        Kiste &k = S.kisten[i];
        if (!k.aktiv) continue;
        k.vorPos = k.pos;
        k.vorRot = k.rot;
        if (k.flug >= 0.0f) k.flug += dt;
        if (!bi.IsActive(k.body)) continue;
        JPH::RVec3 p;
        JPH::Quat q;
        bi.GetPositionAndRotation(k.body, p, q);
        k.pos = {(float)p.GetX(), (float)p.GetY(), (float)p.GetZ()};
        k.rot = {q.GetX(), q.GetY(), q.GetZ(), q.GetW()};
        if (k.pos.y < -3.0f && Horizontal(k.pos) > ARENA_R - 1.0f) {   // ueber den Rand gefallen
            KisteZerbrechen(i, {0, 0, 0}, "Absturz", false);
            continue;
        }
        if (k.flug > 0.0f) {
            // Sicherheitsnetz: rutscht eine geschleuderte Kiste nur, bricht sie trotzdem
            if (k.flug > 2.5f || (k.flug > 0.35f && bi.GetLinearVelocity(k.body).Length() < 1.5f))
                KisteZerbrechen(i, {0, 0, 0}, "Ausrollen");
        }
    }
}

static void EffekteAktualisieren(float dt) {
    for (Truemmer &t : S.truemmer) {
        t.leben -= dt;
        t.vel.y += GRAVITATION * dt;
        t.pos = Vector3Add(t.pos, Vector3Scale(t.vel, dt));
        if (t.pos.y < 0.05f && Horizontal(t.pos) < ARENA_R) {
            t.pos.y = 0.05f;
            if (t.vel.y < 0) t.vel.y *= -0.3f;
            t.vel.x *= 0.7f;
            t.vel.z *= 0.7f;
            t.drehung *= 0.7f;
        }
        t.rot = QuaternionNormalize(QuaternionMultiply(QuaternionFromAxisAngle(t.achse, t.drehung * dt), t.rot));
    }
    S.truemmer.erase(std::remove_if(S.truemmer.begin(), S.truemmer.end(), [](const Truemmer &t) { return t.leben <= 0.0f; }),
                     S.truemmer.end());

    // Pickups: rausspringen, kurz liegen, dann magnetisch zum Spieler
    Vector3 ziel = Vector3Add(FigurPos(), {0, 0.9f, 0});
    float magnet = MagnetRadius();
    for (Pickup &p : S.pickups) {
        p.alter += dt;
        p.drehung += dt * (p.magnet ? 14.0f : 4.0f);
        float abstand = Vector3Distance(p.pos, ziel);
        if (!p.magnet && p.alter > 0.45f && abstand < magnet) p.magnet = true;
        if (p.magnet) {
            p.sog += dt;
            float tempo = 6.0f + 40.0f * p.sog * p.sog + 10.0f * p.sog;
            Vector3 dir = Vector3Normalize(Vector3Subtract(ziel, p.pos));
            p.vel = Vector3Lerp(p.vel, Vector3Scale(dir, tempo), 1.0f - expf(-10.0f * dt));
            p.pos = Vector3Add(p.pos, Vector3Scale(p.vel, dt));
            if (Vector3Distance(p.pos, ziel) < 0.6f) {
                p.alter = -1.0f;
                if (p.gold) { S.gold++; S.goldPop = 1.0f; }
                else { S.silber++; S.silberPop = 1.0f; }
                S.combo++;
                S.pickupsGesammelt++;
                S.comboTimer = 0.7f;
                float pitch = std::min(1.0f + 0.02f * S.combo, 2.2f) * (p.gold ? 0.8f : 1.0f);
                S.sPling.Spielen(pitch, p.gold ? 0.8f : 0.45f);
            }
        } else {
            p.vel.y += GRAVITATION * dt;
            p.pos = Vector3Add(p.pos, Vector3Scale(p.vel, dt));
            if (Horizontal(p.pos) > ARENA_R - 0.6f) {   // nicht ueber den Rand rollen
                float r = Horizontal(p.pos);
                p.pos.x *= (ARENA_R - 0.6f) / r;
                p.pos.z *= (ARENA_R - 0.6f) / r;
                p.vel.x *= -0.4f;
                p.vel.z *= -0.4f;
            }
            if (p.pos.y < 0.25f) {
                p.pos.y = 0.25f;
                if (p.vel.y < 0) p.vel.y *= -0.45f;
                p.vel.x *= 0.8f;
                p.vel.z *= 0.8f;
            }
        }
    }
    S.pickups.erase(std::remove_if(S.pickups.begin(), S.pickups.end(), [](const Pickup &p) { return p.alter < 0.0f; }),
                    S.pickups.end());
    S.comboTimer -= dt;
    if (S.comboTimer <= 0.0f) S.combo = 0;

    // Projektile
    for (Projektil &pr : S.projektile) {
        float schritt = 55.0f * dt;
        pr.leben -= dt;
        JPH::RRayCast strahl{JPH::RVec3(pr.pos.x, pr.pos.y, pr.pos.z), J(Vector3Scale(pr.dir, schritt))};
        JPH::RayCastResult treffer;
        if (S.physik.GetNarrowPhaseQuery().CastRay(strahl, treffer)) {
            Vector3 punkt = Vector3Add(pr.pos, Vector3Scale(pr.dir, schritt * treffer.mFraction));
            JPH::uint64 ud = S.physik.GetBodyInterfaceNoLock().GetUserData(treffer.mBodyID);
            int k = KisteVonKontakt(ud, treffer.mBodyID);
            if (k >= 0) {
                if (S.kisten[k].typ == K_REGENBOGEN) {
                    if (--S.kisten[k].leben <= 0) KisteZerbrechen(k, pr.dir, "Blaster");
                    else S.kisten[k].wackeln = 1.0f;
                } else {
                    KisteZerbrechen(k, pr.dir, "Blaster");
                }
            }
            S.blitze.push_back({punkt, 0.0f, 0.12f, 0.45f, Color{160, 255, 120, 255}});
            pr.leben = -1.0f;
            continue;
        }
        pr.pos = Vector3Add(pr.pos, Vector3Scale(pr.dir, schritt));
    }
    S.projektile.erase(std::remove_if(S.projektile.begin(), S.projektile.end(), [](const Projektil &p) { return p.leben <= 0.0f; }),
                       S.projektile.end());

    for (Blitz &b : S.blitze) b.t += dt;
    S.blitze.erase(std::remove_if(S.blitze.begin(), S.blitze.end(), [](const Blitz &b) { return b.t >= b.dauer; }),
                   S.blitze.end());
    for (Kiste &k : S.kisten) k.wackeln = std::max(0.0f, k.wackeln - dt * 4.0f);

    S.silberPop = std::max(0.0f, S.silberPop - dt * 5.0f);
    S.goldPop = std::max(0.0f, S.goldPop - dt * 4.0f);
    S.kameraWackeln = std::max(0.0f, S.kameraWackeln - dt);
    S.bannerZeit = std::max(0.0f, S.bannerZeit - dt);
    S.kaufBlitz = std::max(0.0f, S.kaufBlitz - dt * 2.0f);
}

// ---------------------------------------------------------------------------
// Zeichnen
// ---------------------------------------------------------------------------
static void HimmelZeichnen(Vector3 kamPos) {
    rlDisableBackfaceCulling();
    rlDisableDepthMask();
    Matrix m = MatrixMultiply(MatrixScale(6000, 6000, 6000), MatrixTranslate(kamPos.x, kamPos.y, kamPos.z));
    DrawMesh(G.himmelKugel, G.himmelMat, m);
    rlEnableDepthMask();
    rlEnableBackfaceCulling();
}

// Schlaeger-Haltung: Neigung nach vorn (theta) und Schwungwinkel (phi) in Grad
static void SchlaegerWinkel(float &theta, float &phi) {
    const float ruheT = -25.0f, ruheP = -35.0f;     // auf der Schulter
    const float ausT = 80.0f, ausP = -155.0f;       // weit ausgeholt (rechts hinten)
    const float endT = 70.0f, endP = 115.0f;        // durchgezogen (links)
    float tf = Tempo();
    auto glatt = [](float x) { x = Clamp(x, 0, 1); return x * x * (3 - 2 * x); };
    switch (S.schlagPhase) {
    case 1: {
        float u = glatt(S.schlagT / (AUSHOLEN / tf));
        theta = Lerp(ruheT, ausT, u);
        phi = Lerp(ruheP, ausP - 15.0f * S.aufladung, u);
        break;
    }
    case 2: {
        float u = Clamp(S.schlagT / (SCHWINGEN / tf), 0, 1);
        u = 1.0f - (1.0f - u) * (1.0f - u);   // schnell raus, am Ende abbremsen
        theta = Lerp(ausT, endT, u);
        phi = Lerp(ausP - 15.0f * S.aufladung, endP, u);
        break;
    }
    case 3: {
        float u = glatt(S.schlagT / (NACHZIEHEN / tf));
        theta = Lerp(endT, ruheT, u);
        phi = Lerp(endP, ruheP + 360.0f, u);   // weiter herum zur Schulter
        break;
    }
    default:
        theta = ruheT;
        phi = ruheP;
    }
}

static void StationenZeichnen(float zeit) {
    for (int i = 0; i < U_ANZAHL; i++) {
        Vector3 p = StationPos(i);
        bool nah = S.naheStation == i;
        bool leistbar = S.stufe[i] < UPGRADE_MAX[i] && Vermoegen() >= Preis(i);
        Color ring = leistbar ? Color{120, 255, 140, 255} : Color{255, 190, 60, 255};
        DrawCylinder({p.x, 0.0f, p.z}, 1.1f, 1.2f, 0.35f, 12, Color{40, 60, 110, 255});
        DrawCylinder({p.x, 0.35f, p.z}, 0.95f, 1.0f, 0.08f, 12, ring);
        DrawCylinder({p.x, 0.43f, p.z}, 0.5f, 0.6f, 0.6f, 10, Color{230, 235, 245, 255});
        float schweben = 1.6f + sinf(zeit * 2.0f + i) * 0.12f;
        Quaternion q = QuaternionFromAxisAngle({0, 1, 0}, zeit * 1.3f + i);
        switch (i) {
        case U_WUCHT: EinzelnZeichnen(M_KISTE, Trafo({p.x, schweben - 0.2f, p.z}, q, 0.55f, {0, -KISTE_H * 0.5f, 0})); break;
        case U_GROESSE: EinzelnZeichnen(M_SCHLAEGER, Trafo({p.x, schweben - 0.55f, p.z}, q, 0.55f)); break;
        case U_TEMPO: EinzelnZeichnen(M_SCHLAEGER, Trafo({p.x, schweben - 0.4f, p.z}, QuaternionMultiply(q, QuaternionFromAxisAngle({0, 0, 1}, 0.9f)), 0.4f), 0.4f); break;
        default: EinzelnZeichnen(M_GOLD, Trafo({p.x, schweben, p.z}, q, 2.5f), 0.4f);
        }
        if (nah) DrawCylinderWires({p.x, 0.0f, p.z}, 2.2f, 2.2f, 0.05f, 24, Fade(ring, 0.8f));
    }
}

static void WeltZeichnen(Vector3 kamPos, float zeit) {
    HimmelZeichnen(kamPos);
    static const char *nur = getenv("CRATED_NUR");   // Debug: nur Kulisse mit diesem Namensanfang
    for (auto &kv : KULISSE)
        if (!nur || kv.first.rfind(nur, 0) == 0) ListeZeichnen(kv.second, kv.second.fest, kv.second.leuchten);
    FliegerZeichnen(zeit);

    // Frachtschiff
    Quaternion qs = QuaternionMultiply(QuaternionFromAxisAngle({0, 1, 0}, S.schiffGier),
                                       QuaternionFromAxisAngle({0, 0, 1}, sinf(zeit * 0.5f) * 0.05f));
    EinzelnZeichnen(M_SCHIFF, Trafo(S.schiffPos, qs));

    // Kisten (zwischen den Physikschritten interpoliert)
    for (const Kiste &k : S.kisten) {
        if (!k.aktiv) continue;
        Vector3 pos = Vector3Lerp(k.vorPos, k.pos, S.alpha);
        Quaternion rot = QuaternionSlerp(k.vorRot, k.rot, S.alpha);
        float hh = KistenHalbHoehe(k);
        float w = k.wackeln > 0.0f ? sinf(k.wackeln * 40.0f) * 0.06f * k.wackeln : 0.0f;
        Matrix m = MatrixTranslate(0, -hh, 0);
        m = MatrixMultiply(m, MatrixScale(1.0f + w, 1.0f - w, 1.0f + w));
        m = MatrixMultiply(m, QuaternionToMatrix(rot));
        m = MatrixMultiply(m, MatrixTranslate(pos.x, pos.y, pos.z));
        (k.typ == K_NORMAL ? M_KISTE : k.typ == K_WEISSBLAU ? M_WEISSBLAU : M_REGENBOGEN).instanzen.push_back(m);
    }
    InstanzenZeichnen(M_KISTE);
    InstanzenZeichnen(M_WEISSBLAU, 0.15f);
    InstanzenZeichnen(M_REGENBOGEN, 0.1f);

    for (const Truemmer &t : S.truemmer) {
        float s = std::min(1.0f, t.leben / 0.35f) * t.skala;
        M_TRUEMMER[t.typ].instanzen.push_back(Trafo(t.pos, t.rot, s));
    }
    for (Modell &m : M_TRUEMMER) InstanzenZeichnen(m);

    for (const Pickup &p : S.pickups) {
        float wippen = p.magnet ? 0.0f : sinf(p.alter * 6.0f) * 0.05f;
        Quaternion q = QuaternionFromAxisAngle({0, 1, 0}, p.drehung);
        (p.gold ? M_GOLD : M_SILBER).instanzen.push_back(Trafo(Vector3Add(p.pos, {0, wippen, 0}), q, p.gold ? 1.6f : 1.4f));
    }
    InstanzenZeichnen(M_SILBER, 0.25f);
    InstanzenZeichnen(M_GOLD, 0.35f);

    for (const Projektil &pr : S.projektile)
        M_PROJEKTIL.instanzen.push_back(Trafo(pr.pos, QuaternionFromVector3ToVector3({0, 0, 1}, pr.dir), 1.6f));
    InstanzenZeichnen(M_PROJEKTIL, 1.0f);

    StationenZeichnen(zeit);

    // Spielfigur mit Baseballschlaeger (rechte Hand)
    Vector3 fp = FigurPos();
    Quaternion qf = QuaternionFromAxisAngle({0, 1, 0}, S.figurGier);
    Matrix figurM = MatrixMultiply(QuaternionToMatrix(qf), MatrixTranslate(fp.x, fp.y, fp.z));
    EinzelnZeichnen(M_FIGUR, figurM);
    float theta, phi;
    SchlaegerWinkel(theta, phi);
    float g = SchlaegerGroesse();
    Matrix sm = MatrixTranslate(0, -0.25f, 0);   // Griff in der Hand, Knauf schaut unten raus
    sm = MatrixMultiply(sm, MatrixScale(g, g, g));
    sm = MatrixMultiply(sm, MatrixRotateX(theta * DEG2RAD));
    sm = MatrixMultiply(sm, MatrixRotateY(phi * DEG2RAD));
    sm = MatrixMultiply(sm, MatrixTranslate(-0.45f, 1.0f, 0.12f));
    sm = MatrixMultiply(sm, figurM);
    EinzelnZeichnen(M_SCHLAEGER, sm, S.aufladung * 0.5f * (S.schlagPhase == 1 ? 1.0f : 0.0f));
    if (S.blaster) {
        Matrix bm = MatrixTranslate(0.47f, 1.0f, 0.25f - 0.08f * S.rueckstoss);
        EinzelnZeichnen(M_BLASTER, MatrixMultiply(bm, figurM));
    }

    // Blob-Schatten unter Figur, Effekte
    rlDisableDepthMask();
    DrawCylinder({fp.x, 0.02f, fp.z}, 0.45f, 0.45f, 0.01f, 16, Fade(Color{20, 40, 30, 255}, 0.4f));
    // Abwurf-Licht unter dem Schiff
    if (S.klappe > 0.0f)
        DrawCylinder(Vector3Add(S.schiffPos, {0, -3.5f, 0}), 1.6f, 2.4f, 2.0f, 12, Fade(Color{120, 230, 255, 255}, 0.25f * S.klappe));
    BeginBlendMode(BLEND_ADDITIVE);
    for (const Blitz &b : S.blitze) {
        float t = b.t / b.dauer;
        DrawSphere(b.pos, b.groesse * (0.5f + t), Fade(b.farbe, 0.6f * (1.0f - t)));
    }
    EndBlendMode();
    rlEnableDepthMask();
}

static void TextMitSchatten(const char *t, int x, int y, int fs, Color c) {
    DrawText(t, x + 2, y + 2, fs, Fade(BLACK, 0.5f));
    DrawText(t, x, y, fs, c);
}

static void HudZeichnen(int breite, int hoehe, Camera3D kamera) {
    int cx = breite / 2, cy = hoehe / 2;
    if (S.blaster) {
        DrawCircleLines(cx, cy, 9, Fade(WHITE, 0.8f));
        DrawCircle(cx, cy, 2, WHITE);
    }
    // Aufladebalken
    if (S.schlagPhase == 1 && S.aufladung > 0.02f) {
        DrawRectangle(cx - 80, cy + 60, 160, 12, Fade(BLACK, 0.5f));
        DrawRectangle(cx - 80, cy + 60, (int)(160 * S.aufladung), 12, S.aufladung >= 1.0f ? Color{255, 90, 60, 255} : Color{255, 200, 60, 255});
    }

    auto zaehler = [&](const char *name, int wert, float pop, Color farbe, int y) {
        float s = 1.0f + 0.35f * pop;
        int fs = (int)(36 * s);
        const char *txt = TextFormat("%s %d", name, wert);
        TextMitSchatten(txt, breite - MeasureText(txt, fs) - 28, y, fs, farbe);
    };
    zaehler("Silber", S.silber, S.silberPop, Color{230, 236, 245, 255}, 20);
    zaehler("Gold", S.gold, S.goldPop, Color{255, 190, 40, 255}, 66);
    if (S.combo > 3) {
        const char *c = TextFormat("x%d", S.combo);
        TextMitSchatten(c, breite - MeasureText(c, 28) - 28, 112, 28, Color{140, 255, 110, 255});
    }

    DrawRectangle(12, 12, 640, 158, Fade(Color{20, 30, 60, 255}, 0.65f));
    TextMitSchatten("WASD laufen, Leertaste springen, Maus umsehen", 24, 22, 18, RAYWHITE);
    TextMitSchatten(S.blaster ? "Linksklick: Schlaeger (halten = aufladen)   Rechtsklick: Blaster"
                              : "Linksklick: Schlaeger (halten = aufladen)   E: Upgrade kaufen",
                    24, 46, 18, RAYWHITE);
    TextMitSchatten(TextFormat("1: Regen %s   K: Kettenreaktion %s   +/-: Regen-Tempo x%.2f",
                               S.gestapelt ? "GESTAPELT" : "LOSE", S.kette ? "AN" : "AUS", S.regenFaktor),
                    24, 74, 18, Color{255, 210, 90, 255});
    TextMitSchatten(TextFormat("R: neu starten   F3: Diagnose   Regen: %.1f Kisten/s", RegenRate()), 24, 98, 18,
                    Color{255, 210, 90, 255});
    TextMitSchatten(TextFormat("Kisten: %d / %d   zerstoert: %d   FPS: %d", S.kistenAktiv, MAX_KISTEN, S.kistenZerstoert, GetFPS()),
                    24, 128, 18, Color{150, 220, 250, 255});

    // Stationen: Beschriftung ueber den Saeulen
    for (int i = 0; i < U_ANZAHL; i++) {
        Vector3 p = Vector3Add(StationPos(i), {0, 2.6f, 0});
        if (Vector3DotProduct(Vector3Subtract(p, kamera.position), Vector3Subtract(kamera.target, kamera.position)) < 0) continue;
        Vector2 s = GetWorldToScreen(p, kamera);
        bool max = S.stufe[i] >= UPGRADE_MAX[i];
        const char *z1 = TextFormat("%s  (Stufe %d)", UPGRADE_NAME[i], S.stufe[i]);
        const char *z2 = max ? "MAXIMAL" : TextFormat("%d Silber", Preis(i));
        int w = std::max(MeasureText(z1, 18), MeasureText(z2, 18)) + 16;
        bool nah = S.naheStation == i;
        DrawRectangle((int)s.x - w / 2, (int)s.y - 26, w, 48, Fade(nah ? Color{30, 80, 50, 255} : Color{20, 30, 60, 255}, 0.75f));
        DrawText(z1, (int)s.x - MeasureText(z1, 18) / 2, (int)s.y - 22, 18, RAYWHITE);
        DrawText(z2, (int)s.x - MeasureText(z2, 18) / 2, (int)s.y, 18,
                 max ? GRAY : Vermoegen() >= Preis(i) ? Color{140, 255, 140, 255} : Color{255, 190, 60, 255});
    }
    if (S.naheStation >= 0) {
        int u = S.naheStation;
        const char *t = S.stufe[u] >= UPGRADE_MAX[u] ? TextFormat("%s: maximal", UPGRADE_NAME[u])
                                                    : TextFormat("[E] %s kaufen: %s  -  %d Silber", UPGRADE_NAME[u], UPGRADE_TEXT[u], Preis(u));
        int w = MeasureText(t, 26);
        DrawRectangle(cx - w / 2 - 14, hoehe - 110, w + 28, 44, Fade(BLACK, 0.6f));
        DrawText(t, cx - w / 2, hoehe - 100, 26, Color{255, 230, 120, 255});
    }
    if (S.bannerZeit > 0.0f) {
        float a = std::min(1.0f, S.bannerZeit * 2.0f);
        int fs = 44;
        int w = MeasureText(S.banner.c_str(), fs);
        DrawText(S.banner.c_str(), cx - w / 2 + 3, 183, fs, Fade(BLACK, 0.5f * a));
        DrawText(S.banner.c_str(), cx - w / 2, 180, fs, Fade(Color{255, 225, 80, 255}, a));
    }
    if (S.kaufBlitz > 0.0f) DrawRectangle(0, 0, breite, hoehe, Fade(Color{255, 255, 200, 255}, 0.15f * S.kaufBlitz));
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
    int x0 = 12, y0 = 186, w = 480, h = 150;
    DrawRectangle(x0, y0, w, h + 118, Fade(BLACK, 0.7f));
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
    DrawText(TextFormat("Frame %.2f ms   Logik %.2f   Physik %.2f   Zeichnen %.2f", jetzt, D.logikMs, D.physikMs, D.zeichnenMs),
             x0 + 8, y0 + h + 8, 16, RAYWHITE);
    DrawText(TextFormat("Bodies: %u aktiv / %u gesamt", aktiv, S.physik.GetNumBodies()), x0 + 8, y0 + h + 32, 16, RAYWHITE);
    DrawText(TextFormat("Truemmer %d   Pickups %d   Projektile %d", (int)S.truemmer.size(), (int)S.pickups.size(),
                        (int)S.projektile.size()), x0 + 8, y0 + h + 56, 16, RAYWHITE);
    DrawText(TextFormat("Spitzen > 20 ms: %d   (F3 aus)", D.spitzen), x0 + 8, y0 + h + 80, 16, D.spitzen ? ORANGE : RAYWHITE);
}

// ---------------------------------------------------------------------------
// Autotest: ein Bot spielt (lose, dann gestapelt), misst und schreibt einen Bericht
// ---------------------------------------------------------------------------
struct Bot {
    bool an = false;
    int phase = 0;
    float phaseZeit = 0.0f;
    float phaseDauer = 90.0f;
    int ziel = -1;
    float zielZeit = 0.0f;
    bool laden = false;
    bool stress = false;        // --stress: Bot steht still, Regen x4 (Leistungstest bis 700 Kisten)
    int screenshots = 0;
    std::string schuss;
    FILE *bericht = nullptr;
    double logikSumme = 0, logikMax = 0, physikSumme = 0, physikMax = 0;
    int frames = 0, maxAktiv = 0, maxKisten = 0, maxTruemmer = 0, maxPickups = 0, haenger = 0;
    int startZerstoert = 0;
};
static Bot B;

static void BotScreenshot(const char *name) {
    if (B.screenshots >= 10) return;
    B.screenshots++;
    B.schuss = TextFormat("autotest_%02d_%s.png", B.screenshots, name);
}

static void BotPhaseStarten() {
    S.gestapelt = B.phase == 1;
    Neustart();
    S.figur->SetPosition(JPH::RVec3(0, 0.1f, -10.0f));
    S.figur->SetLinearVelocity(JPH::Vec3::sZero());
    S.schlaege = S.schlaegeTreffer = S.kettenBrueche = S.geschleudert = 0;
    S.pickupsGespawnt = S.pickupsGesammelt = S.kaeufe = 0;
    B.phaseZeit = 0;
    B.ziel = -1;
    B.logikSumme = B.logikMax = B.physikSumme = B.physikMax = 0;
    B.frames = B.maxAktiv = B.maxKisten = B.maxTruemmer = B.maxPickups = B.haenger = 0;
    B.startZerstoert = S.kistenZerstoert;
}

static void BotPhaseBericht() {
    FILE *f = B.bericht;
    if (!f) return;
    fprintf(f, "\n=== Phase: Kistenregen %s (%.0f s Spielzeit, Regen-Tempo x%.1f) ===\n", B.phase == 0 ? "LOSE" : "GESTAPELT",
            B.phaseZeit, S.regenFaktor);
    fprintf(f, "Kisten abgeworfen (Abwuerfe): %d, zerstoert: %d, liegen noch: %d (Spitze %d)\n", S.abwuerfe,
            S.kistenZerstoert - B.startZerstoert, S.kistenAktiv, B.maxKisten);
    fprintf(f, "Schlaeger: %d Schlaege, %d mit Treffer (%.0f %%), %d Kisten geschleudert, %d Kettenbrueche\n", S.schlaege,
            S.schlaegeTreffer, S.schlaege ? 100.0 * S.schlaegeTreffer / S.schlaege : 0.0, S.geschleudert, S.kettenBrueche);
    fprintf(f, "Pickups: %d gespawnt, %d eingesammelt; Silber %d, Gold %d, Upgrades gekauft %d (Stufen %d/%d/%d/%d)\n",
            S.pickupsGespawnt, S.pickupsGesammelt, S.silber, S.gold, S.kaeufe, S.stufe[0], S.stufe[1], S.stufe[2], S.stufe[3]);
    fprintf(f, "Blaster freigeschaltet: %s, Bot festgesteckt: %d\n", S.blaster ? "ja" : "nein", B.haenger);
    fprintf(f, "CPU je Frame: Logik Schnitt %.3f / Max %.2f ms, Physik Schnitt %.3f / Max %.2f ms\n",
            B.logikSumme / std::max(1, B.frames), B.logikMax, B.physikSumme / std::max(1, B.frames), B.physikMax);
    fprintf(f, "Spitzenwerte: aktive Bodies %d, Truemmer %d, Pickups %d\n", B.maxAktiv, B.maxTruemmer, B.maxPickups);
    fflush(f);
}

static void BotSteuern(Eingabe &in, float dt) {
    B.phaseZeit += dt;
    B.zielZeit += dt;
    if (B.stress) return;
    Vector3 fp = FigurPos();
    if (B.ziel < 0 || !S.kisten[B.ziel].aktiv || B.zielZeit > 6.0f) {
        if (B.ziel >= 0 && B.zielZeit > 6.0f) B.haenger++;
        B.ziel = -1;
        float beste = 1e9f;
        for (int i = 0; i < (int)S.kisten.size(); i++) {
            const Kiste &k = S.kisten[i];
            if (!k.aktiv || k.pos.y > 2.0f || k.flug >= 0.0f || Horizontal(k.pos) > LAUF_R) continue;
            float d = Vector3Distance({k.pos.x, 0, k.pos.z}, {fp.x, 0, fp.z});
            if (d < beste) { beste = d; B.ziel = i; }
        }
        B.zielZeit = 0;
        B.laden = rand() % 3 == 0;
        // ab und zu einkaufen (prueft die Kauf-Logik)
        for (int u = 0; u < U_ANZAHL; u++)
            if (S.stufe[u] < UPGRADE_MAX[u] && Vermoegen() >= Preis(u)) { Kaufen(u); break; }
        if (B.ziel < 0) return;
    }
    const Kiste &k = S.kisten[B.ziel];
    Vector3 d = {k.pos.x - fp.x, 0, k.pos.z - fp.z};
    float dist = Vector3Length(d);
    S.blickGier = atan2f(d.x, d.z);
    S.blickNick = 0.3f;
    float reichweite = 0.7f + 2.1f * SchlaegerGroesse();
    if (dist > reichweite * 0.8f) in.bewegung.y = 1;
    if (dist < reichweite * 0.9f && S.schlagPhase == 0) in.schlagDruck = true;
    in.schlagHalten = B.laden && S.schlagPhase == 1;
}

static void BotMessen() {
    B.frames++;
    B.logikSumme += D.logikMs;
    B.logikMax = std::max(B.logikMax, D.logikMs);
    B.physikSumme += D.physikMs;
    B.physikMax = std::max(B.physikMax, D.physikMs);
    B.maxAktiv = std::max(B.maxAktiv, (int)S.physik.GetNumActiveBodies(JPH::EBodyType::RigidBody));
    B.maxKisten = std::max(B.maxKisten, S.kistenAktiv);
    B.maxTruemmer = std::max(B.maxTruemmer, (int)S.truemmer.size());
    B.maxPickups = std::max(B.maxPickups, (int)S.pickups.size());
}

// ---------------------------------------------------------------------------
// Hauptprogramm
// ---------------------------------------------------------------------------
int main(int argc, char **argv) {
    // --demo <frames> <datei>: automatischer Ablauf mit Screenshot (Tests)
    int demoFrames = 0;
    const char *demoDatei = "crated_demo.png";
    float demoGier = 0.0f;
    bool demoStapel = false;
    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--demo") && i + 2 < argc) {
            demoFrames = atoi(argv[i + 1]);
            demoDatei = argv[i + 2];
        }
        if (!strcmp(argv[i], "--gestapelt")) demoStapel = true;
        if (!strcmp(argv[i], "--blick") && i + 1 < argc) demoGier = (float)atof(argv[i + 1]) * DEG2RAD;
        if (!strcmp(argv[i], "--autotest")) { B.an = true; demoFrames = 1 << 30; }
        if (!strcmp(argv[i], "--stress")) { B.an = B.stress = true; demoFrames = 1 << 30; }
        if (!strcmp(argv[i], "--dauer") && i + 1 < argc) B.phaseDauer = (float)atof(argv[i + 1]);
    }

    {
        ChangeDirectory(GetApplicationDirectory());
        D.log = fopen("crated_log.txt", "w");
        time_t t = time(nullptr);
        LogZeile("Crated Prototyp v4 - Log vom %s", ctime(&t));
        SetTraceLogCallback(RaylibLog);
    }
    SetConfigFlags(FLAG_MSAA_4X_HINT | FLAG_WINDOW_RESIZABLE | (demoFrames ? 0 : FLAG_VSYNC_HINT));
    InitWindow(1600, 900, "Crated – Prototyp v4");
    InitAudioDevice();
    if (!demoFrames) DisableCursor();
    ChangeDirectory(GetApplicationDirectory());

    // Shader
    G.instanz = LoadShaderFromMemory(VS_INSTANZ, FS_LICHT);
    G.instanz.locs[SHADER_LOC_MATRIX_MVP] = GetShaderLocation(G.instanz, "mvp");
    G.instanz.locs[SHADER_LOC_MATRIX_MODEL] = GetShaderLocationAttrib(G.instanz, "instanceTransform");
    G.einzeln = LoadShaderFromMemory(VS_EINZELN, FS_LICHT);
    G.einzeln.locs[SHADER_LOC_MATRIX_MVP] = GetShaderLocation(G.einzeln, "mvp");
    G.einzeln.locs[SHADER_LOC_MATRIX_MODEL] = GetShaderLocation(G.einzeln, "matModel");
    G.himmel = LoadShaderFromMemory(VS_EINZELN, FS_HIMMEL);
    G.himmel.locs[SHADER_LOC_MATRIX_MVP] = GetShaderLocation(G.himmel, "mvp");
    G.himmel.locs[SHADER_LOC_MATRIX_MODEL] = GetShaderLocation(G.himmel, "matModel");
    G.locSonneI = GetShaderLocation(G.instanz, "sonnenRichtung");
    G.locKameraI = GetShaderLocation(G.instanz, "kameraPos");
    G.locLeuchtenI = GetShaderLocation(G.instanz, "leuchten");
    G.locSonneE = GetShaderLocation(G.einzeln, "sonnenRichtung");
    G.locKameraE = GetShaderLocation(G.einzeln, "kameraPos");
    G.locLeuchtenE = GetShaderLocation(G.einzeln, "leuchten");
    G.locKameraH = GetShaderLocation(G.himmel, "kameraPos");
    Vector3 sonne = Vector3Normalize({-0.45f, -1.0f, -0.35f});
    SetShaderValue(G.instanz, G.locSonneI, &sonne, SHADER_UNIFORM_VEC3);
    SetShaderValue(G.einzeln, G.locSonneE, &sonne, SHADER_UNIFORM_VEC3);
    G.himmelKugel = GenMeshSphere(1.0f, 24, 24);
    G.himmelMat = LoadMaterialDefault();
    G.himmelMat.shader = G.himmel;

    // Modelle
    ModellLaden(M_KISTE, "assets/kiste.glb");
    ModellLaden(M_WEISSBLAU, "assets/kiste_weissblau.glb");
    ModellLaden(M_REGENBOGEN, "assets/kiste_regenbogen.glb");
    ModellLaden(M_FIGUR, "assets/figur.glb");
    ModellLaden(M_SCHLAEGER, "assets/schlaeger.glb");
    ModellLaden(M_BLASTER, "assets/blaster.glb");
    ModellLaden(M_PROJEKTIL, "assets/projektil.glb");
    ModellLaden(M_SILBER, "assets/silber.glb");
    ModellLaden(M_GOLD, "assets/gold.glb");
    ModellLaden(M_SCHIFF, "assets/frachtschiff.glb");
    const char *truemmerDateien[6] = {"assets/truemmer_planke_lang.glb", "assets/truemmer_planke_kurz.glb",
                                      "assets/truemmer_leiste.glb", "assets/truemmer_deckel.glb",
                                      "assets/truemmer_eckwinkel.glb", "assets/truemmer_splitter.glb"};
    for (int i = 0; i < 6; i++) ModellLaden(M_TRUEMMER[i], truemmerDateien[i]);
    KulisseLaden();

    // Sounds (synthetisch)
    S.sPling = SoundErzeugen(0.12f, [](float t, float u) {
        return (sinf(2 * PI * 1320 * t) * 0.6f + sinf(2 * PI * 2640 * t) * 0.25f) * expf(-u * 5.0f);
    }, 12);
    S.sKnacks = SoundErzeugen(0.22f, [](float t, float u) {
        static float tief = 0;
        tief += (Zufall(-1, 1) - tief) * 0.25f;
        return (tief * 1.6f + sinf(2 * PI * 95 * t) * 0.5f) * expf(-u * 6.0f);
    });
    S.sSchuss = SoundErzeugen(0.14f, [](float t, float u) {
        float f = 1100.0f - 800.0f * u;
        return (sinf(2 * PI * f * t) > 0 ? 0.35f : -0.35f) * (1.0f - u);
    });
    S.sSchwung = SoundErzeugen(0.22f, [](float, float u) {
        static float tief = 0;
        tief += (Zufall(-1, 1) - tief) * (0.03f + 0.25f * u);
        return tief * 2.4f * sinf(PI * u);
    });
    S.sKlatsch = SoundErzeugen(0.3f, [](float t, float u) {   // dumpfer Schlag + Holzknacken
        static float tief = 0;
        tief += (Zufall(-1, 1) - tief) * 0.4f;
        float bums = sinf(2 * PI * (70 + 60 * (1 - u)) * t) * expf(-u * 7.0f);
        return bums * 0.9f + tief * expf(-u * 14.0f) * 1.2f;
    }, 6);
    S.sFanfare = SoundErzeugen(0.7f, [](float t, float u) {   // kleines Dur-Arpeggio
        float f = u < 0.2f ? 523.0f : u < 0.4f ? 659.0f : u < 0.6f ? 784.0f : 1047.0f;
        return (sinf(2 * PI * f * t) * 0.5f + sinf(4 * PI * f * t) * 0.15f) * (1.0f - u * 0.6f);
    }, 3);
    S.sKauf = SoundErzeugen(0.35f, [](float t, float u) {
        float f = 600.0f + 900.0f * u;
        return sinf(2 * PI * f * t) * 0.5f * (1.0f - u);
    }, 3);

    // Physik
    JPH::RegisterDefaultAllocator();
    JPH::Factory::sInstance = new JPH::Factory();
    JPH::RegisterTypes();
    S.temp = new JPH::TempAllocatorImpl(32 * 1024 * 1024);
    int threads = std::max(1, (int)std::thread::hardware_concurrency() - 1);
    S.jobs = new JPH::JobSystemThreadPool(JPH::cMaxPhysicsJobs, JPH::cMaxPhysicsBarriers, threads);
    S.physik.Init(16384, 0, 65536, 32768, S.bpInterface, S.objVsBp, S.objPair);
    S.physik.SetGravity(JPH::Vec3(0, GRAVITATION, 0));
    S.physik.SetContactListener(&S.kontakte);
    S.kistenForm = new JPH::BoxShape(JPH::Vec3(KISTE_HALB, KISTE_H * 0.5f, KISTE_HALB), 0.03f);
    S.grossForm = new JPH::BoxShape(JPH::Vec3(2 * KISTE_HALB, KISTE_H, 2 * KISTE_HALB), 0.05f);
    {   // Arena-Boden: Zylinder (runde Plattform)
        JPH::BodyCreationSettings bcs(new JPH::CylinderShape(0.5f, ARENA_R), JPH::RVec3(0, -0.5f, 0),
                                      JPH::Quat::sIdentity(), JPH::EMotionType::Static, Layers::STATISCH);
        bcs.mFriction = 0.8f;
        S.physik.GetBodyInterface().CreateAndAddBody(bcs, JPH::EActivation::DontActivate);
    }

    if (demoStapel) S.gestapelt = true;
    if (demoFrames && !B.an) D.overlay = true;
    if (B.an) {
        B.bericht = fopen("crated_autotest.txt", "w");
        if (B.bericht) fprintf(B.bericht, "Crated v4 Autotest (Bot spielt je %.0f s: Regen lose, dann gestapelt)\n", B.phaseDauer);
        S.regenFaktor = B.stress ? 4.0f : 2.0f;   // schnelleres Regen-Tempo als Belastungstest
    }
    Neustart();
    FigurErzeugen({0, 0.1f, -10.0f});
    S.blickGier = demoGier;   // Blick zur Arenamitte (+Z)
    S.figurGier = demoGier;
    S.physik.OptimizeBroadPhase();

    Camera3D kamera{};
    kamera.up = {0, 1, 0};
    kamera.fovy = 62.0f;
    kamera.projection = CAMERA_PERSPECTIVE;
    rlSetClipPlanes(0.3, 9000.0);

    if (B.an) BotPhaseStarten();
    float akku = 0.0f;
    const float SCHRITT = 1.0f / 60.0f;
    int frame = 0;
    float weltZeit = 0.0f;

    while (!WindowShouldClose()) {
        float dt = std::min(GetFrameTime(), 0.05f);
        if (demoFrames) dt = SCHRITT;
        frame++;

        // Eingabe
        Eingabe in;
        if (IsKeyDown(KEY_W)) in.bewegung.y += 1;
        if (IsKeyDown(KEY_S)) in.bewegung.y -= 1;
        if (IsKeyDown(KEY_D)) in.bewegung.x += 1;
        if (IsKeyDown(KEY_A)) in.bewegung.x -= 1;
        // Tastendruecke merken, bis ein Simulationsschritt sie verarbeitet hat
        static bool merkSprung = false, merkSchlag = false, merkKauf = false;
        merkSprung |= IsKeyPressed(KEY_SPACE);
        merkSchlag |= IsMouseButtonPressed(MOUSE_BUTTON_LEFT);
        merkKauf |= IsKeyPressed(KEY_E);
        in.springen = merkSprung;
        in.schlagDruck = merkSchlag;
        in.kaufen = merkKauf;
        in.schlagHalten = IsMouseButtonDown(MOUSE_BUTTON_LEFT);
        in.schiessen = IsMouseButtonDown(MOUSE_BUTTON_RIGHT);
        if (!demoFrames) {
            Vector2 md = GetMouseDelta();
            S.blickGier -= md.x * 0.0025f;
            S.blickNick = Clamp(S.blickNick + md.y * 0.0025f, -0.7f, 1.2f);
        } else if (B.an) {
            in = Eingabe{};
            merkSchlag = merkSprung = merkKauf = false;
            BotSteuern(in, dt);
        } else {
            // Demo: Kisten regnen lassen, zur Mitte laufen, aufgeladen schlagen
            in = Eingabe{};
            if (frame > 360 && frame < 420) in.bewegung.y = 1;
            if (frame == 430 || frame == 520) in.schlagDruck = true;
            in.schlagHalten = (frame > 430 && frame < 470);
            S.blickNick = 0.18f;
        }
        if (IsKeyPressed(KEY_ONE)) {
            S.gestapelt = !S.gestapelt;
            Banner(S.gestapelt ? "Kistenregen: GESTAPELT" : "Kistenregen: LOSE", 1.5f);
        }
        if (IsKeyPressed(KEY_K)) {
            S.kette = !S.kette;
            Banner(S.kette ? "Kettenreaktion AN" : "Kettenreaktion AUS", 1.5f);
        }
        if (IsKeyPressed(KEY_EQUAL) || IsKeyPressed(KEY_KP_ADD) || IsKeyPressed(KEY_RIGHT_BRACKET))
            S.regenFaktor = std::min(4.0f, S.regenFaktor * 1.5f);
        if (IsKeyPressed(KEY_MINUS) || IsKeyPressed(KEY_KP_SUBTRACT) || IsKeyPressed(KEY_SLASH))
            S.regenFaktor = std::max(0.25f, S.regenFaktor / 1.5f);
        if (IsKeyPressed(KEY_R)) Neustart();
        if (IsKeyPressed(KEY_F3)) D.overlay = !D.overlay;

        double tLogik = GetTime();
        float simDt = dt;
        if (S.hitstop > 0.0f) {   // Hitstop: Spielzeit steht kurz still
            S.hitstop -= dt;
            simDt = 0.0f;
        }
        weltZeit += dt;
        int teile = (int)ceilf(simDt / SCHRITT);
        for (int i = 0; i < teile; i++) {
            float t = simDt / teile;
            FigurAktualisieren(t, in);
            in.springen = in.schlagDruck = in.kaufen = false;
            merkSprung = merkSchlag = merkKauf = false;
            EffekteAktualisieren(t);
            S.spielzeit += t;
            SchiffAktualisieren(t);
        }
        if (teile == 0) EffekteAktualisieren(0.0f);
        double tPhysik = GetTime();
        D.logikMs = (tPhysik - tLogik) * 1000.0;
        akku += simDt;
        while (akku >= SCHRITT) {
            akku -= SCHRITT;
            S.physik.Update(SCHRITT, 1, S.temp, S.jobs);
            KistenPhysikLesen(SCHRITT);
            KontakteAuswerten();
        }
        S.alpha = akku / SCHRITT;
        double tZeichnen = GetTime();
        D.physikMs = (tZeichnen - tPhysik) * 1000.0;

        // Kamera hinter der Figur
        Vector3 fp = FigurPos();
        Vector3 ziel = Vector3Add(fp, {0, 2.0f, 0});
        Vector3 rechts = {-cosf(S.blickGier), 0, sinf(S.blickGier)};
        ziel = Vector3Add(ziel, Vector3Scale(rechts, -0.7f));
        Vector3 rueck = Vector3Scale(KameraVorwaerts(), -7.5f);
        kamera.position = Vector3Add(ziel, rueck);
        if (kamera.position.y < 0.4f && Horizontal(kamera.position) < ARENA_R) kamera.position.y = 0.4f;
        kamera.target = Vector3Add(ziel, Vector3Scale(KameraVorwaerts(), 10.0f));
        if (S.kameraWackeln > 0.0f) {
            float w = S.kameraWackeln * 0.35f;
            kamera.position = Vector3Add(kamera.position, {Zufall(-w, w), Zufall(-w, w), Zufall(-w, w)});
        }
        SetShaderValue(G.instanz, G.locKameraI, &kamera.position, SHADER_UNIFORM_VEC3);
        SetShaderValue(G.einzeln, G.locKameraE, &kamera.position, SHADER_UNIFORM_VEC3);
        SetShaderValue(G.himmel, G.locKameraH, &kamera.position, SHADER_UNIFORM_VEC3);

        bool zeichnen = !B.an || frame % 4 == 0 || !B.schuss.empty();
        if (zeichnen) {
            BeginDrawing();
            ClearBackground(Color{180, 226, 255, 255});
            BeginMode3D(kamera);
            WeltZeichnen(kamera.position, weltZeit);
            EndMode3D();
            HudZeichnen(GetScreenWidth(), GetScreenHeight(), kamera);
            DiagnoseZeichnen();
            D.zeichnenMs = (GetTime() - tZeichnen) * 1000.0;
            EndDrawing();
        }
        if (B.an) {
            if (zeichnen && !B.schuss.empty()) { TakeScreenshot(B.schuss.c_str()); B.schuss.clear(); }
            BotMessen();
            if (fabsf(B.phaseZeit - B.phaseDauer * 0.5f) < 0.009f) BotScreenshot(B.phase == 0 ? "mitte_lose" : "mitte_gestapelt");
            if (fabsf(B.phaseZeit - (B.phaseDauer - 1.0f)) < 0.009f) BotScreenshot(B.phase == 0 ? "ende_lose" : "ende_gestapelt");
            if (B.phaseZeit >= B.phaseDauer) {
                BotPhaseBericht();
                B.phase++;
                if (B.phase >= 2 || B.stress) break;
                BotPhaseStarten();
            }
        }

        // Frame-Zeit erfassen, Spitzen mit Kontext ins Log
        float frameMs = GetFrameTime() * 1000.0f;
        D.verlauf[D.pos] = frameMs;
        D.pos = (D.pos + 1) % 240;
        if (frame > 60) {
            D.alle.push_back(frameMs);
            if (frameMs > 20.0f && !demoFrames) {
                D.spitzen++;
                LogZeile("SPITZE %.1f ms (Frame %d, t=%.1fs): Logik %.2f, Physik %.2f, Zeichnen %.2f ms | zerstoert im Frame %d, "
                         "aktive Bodies %u, Kisten %d, Truemmer %d, Pickups %d",
                         frameMs, frame, GetTime(), D.logikMs, D.physikMs, D.zeichnenMs, D.zerstoertImFrame,
                         S.physik.GetNumActiveBodies(JPH::EBodyType::RigidBody), S.kistenAktiv, (int)S.truemmer.size(),
                         (int)S.pickups.size());
            }
        }
        D.zerstoertImFrame = 0;

        // VSync-Pruefung: ignoriert der Treiber VSync, per SetTargetFPS begrenzen
        if (!demoFrames && frame >= 30 && frame <= 150) {
            static double summe = 0;
            summe += GetFrameTime();
            if (frame == 150) {
                int hz = GetMonitorRefreshRate(GetCurrentMonitor());
                if (hz < 30) hz = 144;
                double schnitt = summe / 121.0;
                bool vsyncAktiv = schnitt > 0.85 / hz;
                if (!vsyncAktiv) SetTargetFPS(hz);
                LogZeile("[CRATED] Monitor %d Hz, gemessen %.3f ms/Frame -> VSync %s", hz, schnitt * 1000.0,
                         vsyncAktiv ? "aktiv" : "wird ignoriert, FPS-Limit gesetzt");
            }
        }

        if (demoFrames && frame == demoFrames) {
            LogZeile("[CRATED] Demo-Ende: Kamera (%.1f %.1f %.1f) Ziel (%.1f %.1f %.1f) Figur (%.1f %.1f %.1f)",
                     kamera.position.x, kamera.position.y, kamera.position.z, kamera.target.x, kamera.target.y,
                     kamera.target.z, fp.x, fp.y, fp.z);
            for (int i = 0; i < 3 && i < (int)S.kisten.size(); i++) {
                const Kiste &k = S.kisten[i];
                LogZeile("[CRATED] Kiste %d pos (%.2f %.2f %.2f) rot (%.2f %.2f %.2f %.2f) vorRot (%.2f %.2f %.2f %.2f)", i,
                         k.pos.x, k.pos.y, k.pos.z, k.rot.x, k.rot.y, k.rot.z, k.rot.w, k.vorRot.x, k.vorRot.y,
                         k.vorRot.z, k.vorRot.w);
            }
            TakeScreenshot(demoDatei);
            break;
        }
    }

    if (!D.alle.empty()) {
        std::vector<float> v = D.alle;
        std::sort(v.begin(), v.end());
        double summe = 0;
        for (float f : v) summe += f;
        LogZeile("STATISTIK: %d Frames, Schnitt %.2f ms (%.0f FPS), Median %.2f, 99%% %.2f, Max %.2f ms, Spitzen > 20 ms: %d, "
                 "Kisten zerstoert: %d",
                 (int)v.size(), summe / v.size(), 1000.0 * v.size() / summe, v[v.size() / 2], v[(size_t)(v.size() * 0.99)],
                 v.back(), D.spitzen, S.kistenZerstoert);
    }

    AlleKistenEntfernen();
    S.figur = nullptr;
    delete S.jobs;
    delete S.temp;
    JPH::UnregisterTypes();
    delete JPH::Factory::sInstance;
    JPH::Factory::sInstance = nullptr;
    CloseAudioDevice();
    CloseWindow();
    if (D.log) fclose(D.log);
    if (B.bericht) fclose(B.bericht);
    return 0;
}
