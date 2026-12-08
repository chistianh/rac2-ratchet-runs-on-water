// SPDX-License-Identifier: GPL-3.0-or-later
//
// Correr sobre el lodo — Ratchet & Clank 2: Going Commando (PAL).
//
// FASE 1: la carrera. Cuando Ratchet cae al lodo y empieza a hundirse (estado 0x65 del juego),
// machacar X lo pone a correr sobre la superficie con una zancada nueva, hecha por código, copiada
// de la carrera de Ryu sobre el agua (Ninja Gaiden). Al empezar se equipa la omnillave.
//
//   - Las oportunidades del juego no se tocan: el juego suma 1 al contador de escapes en cada
//     entrada en el lodo (hero+0x18C0) y con 3 ya no deja salir. Correr no devuelve ninguna:
//     1.ª entrada, machacas, corre; deja de machacar, cae (2.ª entrada); machacas, corre; cae (3.ª)
//     y se hunde y muere.
//   - Mientras se hunde con oportunidades, el mod esconde la X al juego (su salto de escape) y la
//     cuenta él: dos pulsaciones a menos de MR_WINDOW segundos arrancan la carrera.
//   - Corriendo, el mod lleva al héroe (hero_set_pose, sin la actualización del juego): sigue el
//     stick respecto a la cámara (sin stick, recto hacia donde mira), no atraviesa paredes y, al
//     pisar suelo firme, devuelve el control al juego. Si pasan más de MR_WINDOW segundos sin
//     pulsar X, lo suelta cayendo justo bajo la superficie y el juego cuenta otra entrada.
//
// Variables de entorno para las pruebas por script (después serán ajustes del lanzador):
//   MR_WINDOW  segundos entre pulsaciones (0.35)       MR_SPEED  unidades por tick (0.09)
//   MR_HZ      zancadas por segundo (2.1)              MR_AMP    escala de la zancada (1)
//   MR_SINK    altura de los pies sobre el lodo (-0.1) MR_SEQ    animación de fondo (0, reposo)
//   MR_LOG=1   registro de cada tick en el lodo         MR_HELD=1 registra lo que lleva encima
//   MR_POSE=1/2 laboratorio: zancada fija (MR_PHASE) o animada sin correr, desde el tick MR_START
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "openrac/games/rac2.hpp"
#include "openrac/mod.hpp"

namespace {

using gaddr = uint32_t;

// El héroe en PAL (comprobado en el juego).
constexpr gaddr k_hero_pal = 0x00189EA0u;

constexpr uint32_t k_pos = 0x80u;          // 3 floats
constexpr uint32_t k_vel = 0xF0u;          // 3 floats, unidades por tick
constexpr uint32_t k_ticks_in_state = 0x1B8u;
constexpr uint32_t k_water_z = 0x330u;     // altura de la superficie del agua (la del último charco)
constexpr uint32_t k_sink_z = 0x334u;      // altura de la superficie del lodo
constexpr uint32_t k_ground_type = 0x1490u;  // short: 3 lodo
constexpr uint32_t k_escapes = 0x18C0u;    // +1 al entrar en 0x65; escape si < 3
constexpr uint32_t k_moby = 0x2290u;
constexpr uint32_t k_state = 0x2294u;
constexpr uint32_t k_health = 0x24CCu;

constexpr int32_t k_state_idle = 0x00;
constexpr int32_t k_state_fall = 0x06;
constexpr int32_t k_state_double_jump = 0x0E;  // X en el aire: el doble salto (su animación y su sonido)
constexpr int32_t k_state_mud_sink = 0x65;
constexpr int32_t k_state_water_still = 0x35;  // flotando quieto (Tabora, en el juego)
constexpr int32_t k_state_water_swim = 0x36;   // nadando
constexpr int32_t k_escapes_max = 3;      // con 3 el juego ya no deja salir

constexpr int32_t k_item_wrench = 10;     // la omnillave (12 es el Guante Bomba)
constexpr uint32_t k_surface_mud = 3;     // tipo de superficie del lodo (5 bits bajos)
constexpr uint8_t k_cross_bit = 0x40;     // X en el byte 1 del mando (a 0 al pulsarla)
constexpr uint8_t k_square_bit = 0x80;    // cuadrado, en el mismo byte
constexpr float k_ticks_per_second = 50.0f;

// PAL: SetHeroMoveState de cada planeta (el código del héroe va en el de cada nivel), si el port
// no la encuentra por su nombre. Direcciones del decomp (include/names/pal.h).
struct LevelAddress {
    int level;
    gaddr address;
};
constexpr LevelAddress k_set_state_pal[] = {
    {1, 0x002BEC60u},   // Oozla
    {3, 0x002C7068u},   // Endako
    {4, 0x002E7DA8u},   // Barlow
    {7, 0x002BE8C8u},   // Siberius
    {8, 0x002D3078u},   // Tabora
    {9, 0x002C3708u},   // Dobbo (hero_l09_set_state)
    {12, 0x002C8C58u},  // Todano (hero_l12_set_action)
    {13, 0x002CF0A0u},  // Boldan (hero_set_action_state)
    {17, 0x002C5620u},  // Smolg (la misma función que Boldan)
    {11, 0x002D9038u},  // Joba
    {16, 0x002C0CB0u},  // Snivelak
    // Los niveles que comparten el código del héroe de Aranos (hero_l00_set_action, func_PAL_L00_002C4480).
    {0, 0x002C4480u},   // Aranos (tutorial)
    {2, 0x002C7900u},   // Nebulosa Maktar
    {5, 0x002DCC80u},   // Sistema Feltzin
    {6, 0x00303C80u},   // Notak
    {10, 0x002DF180u},  // Nube Hrugis
    {14, 0x002CBD80u},  // Prisión de Aranos
    {15, 0x002DD300u},  // Gorn
    {24, 0x002C3500u},
    {25, 0x002D7600u},  // Nebulosa Wupash
    {26, 0x002C4C80u},
    {30, 0x002CB280u},  // Museo de Insomniac
};
using SetStateFn = int32_t (*)(int32_t, int32_t);

openrac::Mod* s_mod = nullptr;
gaddr s_hero = 0;
uint32_t s_tick = 0;

template <class T>
T& ref(gaddr at) {
    return s_mod->memory().ref<T>(at);
}

void log(const char* fmt, ...) {
    char text[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(text, sizeof text, fmt, args);
    va_end(args);
    s_mod->info(std::string("lodo: ") + text);
}

float env_float(const char* name, float fallback) {
    const char* text = std::getenv(name);
    return text != nullptr && *text ? static_cast<float>(std::atof(text)) : fallback;
}

// Ajustes.
float s_window = 0.35f;
float s_speed = 0.14f;
float s_hz = 2.1f;       // laboratorio: ciclos por segundo
float s_step = 0.42f;    // segundos por salto (Ryu: 0,29; Christian los quiere más lentos y largos: ~2,9 u)
float s_hop = 0.9f;      // altura del salto
float s_contact = 0.2f;  // fracción de cada salto con el pie en el lodo
float s_amp = 1.0f;
float s_sink = 0.2f;  // los pies algo por encima de la superficie: la suela roza el lodo
// Los brazos, en grados: cuánto bajan desde la cruz (90 = pegados al cuerpo), cuánto van y vienen
// delante y detrás, cuánto sube el que va atrás, y el codo doblado.
float s_arm_open = 40.0f;
float s_arm_swing = 45.0f;
float s_arm_lift = 15.0f;
float s_elbow = 70.0f;
// Las pisadas: sonidos del jugador en la carpeta del mod (pisada1, pisada2... o pisada, en .ogg o
// .wav), si los hay; el mod no lleva ninguno. Se turnan, un pie cada uno.
int s_step_sounds[4] = {-1, -1, -1, -1};
int s_step_sound_count = 0;
int s_water_sounds[4] = {-1, -1, -1, -1};  // en el agua: agua1, agua2... o agua
int s_water_sound_count = 0;
float s_step_volume = 1.0f;
uint32_t s_base_seq = 0;
bool s_verbose = false;

// ---------------------------------------------------------------------------------------------
// Mando
// ---------------------------------------------------------------------------------------------

bool s_cross_was_down = false;
uint32_t s_new_presses = 0;  // pulsaciones de X desde la última actualización del héroe
bool s_hide_cross = false;   // lo decide la actualización del héroe para el siguiente tick
bool s_hide_square = false;  // corriendo y al saltar: que cuadrado no dé un golpe de omnillave
bool s_water_combo = false;  // en el agua: X con cuadrado sí llega al juego (su salto)
// Lecturas del mando desde la última actualización del héroe. Si pasan varias sin ella, el juego
// está en pausa o en un menú: X y cuadrado van tal cual (si no, el menú no se puede usar).
uint32_t s_pads_since_update = 0;
constexpr uint32_t k_pads_paused = 4;
bool s_square_down = false;
bool s_square_was_down = false;
uint32_t s_combo_presses = 0;  // X + cuadrado: una de las dos recién pulsada con la otra abajo
float s_stick_x = 0.0f, s_stick_y = 0.0f;  // stick izquierdo, -1 a 1 (y positivo = adelante)

void on_pad(int port, uint8_t* report, int size) {
    if (port != 0 || size < 2) {
        return;
    }
    const bool down = (report[1] & k_cross_bit) == 0;
    const bool square = (report[1] & k_square_bit) == 0;
    if (++s_pads_since_update > k_pads_paused) {
        // En pausa: nada de lo que se pulse cuenta para la carrera, y el mando no se toca.
        if (s_pads_since_update == k_pads_paused + 1 && s_verbose) log("pausa o menú: el mando va tal cual");
        s_cross_was_down = down;
        s_square_was_down = square;
        s_new_presses = 0;
        s_combo_presses = 0;
        return;
    }
    if (down && !s_cross_was_down && !square) {
        ++s_new_presses;  // X sola: con cuadrado es el salto, no machaca
    }
    if (down && square && (!s_cross_was_down || !s_square_was_down)) {
        ++s_combo_presses;
    }
    s_cross_was_down = down;
    s_square_was_down = square;
    s_square_down = square;
    if (size >= 6) {
        // Bytes 2 a 5: stick derecho x, y; izquierdo x, y (128 en el centro, arriba es 0).
        s_stick_x = (static_cast<float>(report[4]) - 128.0f) / 127.0f;
        s_stick_y = (128.0f - static_cast<float>(report[5])) / 127.0f;
    }
    if (s_hide_cross && !(s_water_combo && square)) {
        report[1] |= k_cross_bit;
    }
    if (s_hide_square) {
        report[1] |= k_square_bit;
    }
}

uint32_t take_presses() {
    const uint32_t n = s_new_presses;
    s_new_presses = 0;
    return n;
}

// ---------------------------------------------------------------------------------------------
// La zancada de Ryu sobre el esqueleto de Ratchet
// ---------------------------------------------------------------------------------------------
//
// El esqueleto de Ratchet en GC (moby_0.glb): sus giros de reposo son la identidad, así que los
// ejes de cada hueso son los del modelo: X hacia delante, Y a su izquierda, Z arriba.
//   1 pelvis; 2-6 columna; 7 cuello; 8 cabeza
//   52 clavícula, 53 hombro, 54 codo, 56 muñeca (derecha, -Y); 72, 73, 74, 76 (izquierda, +Y)
//   92 cadera, 93 rodilla, 94 tobillo, 95 pie (derecha); 98, 99, 100, 101 (izquierda)
// Ángulos en grados. Giro positivo sobre +Y: inclina hacia delante lo que apunta arriba (columna)
// y lleva hacia atrás lo que apunta abajo (piernas, brazos bajados).

constexpr float k_deg = 3.14159265f / 180.0f;
constexpr float k_tau = 6.2831853f;

struct Quat {
    float x, y, z, w;
};

Quat axis_angle(float ax, float ay, float az, float degrees) {
    const float h = degrees * k_deg * 0.5f, s = std::sin(h);
    return {ax * s, ay * s, az * s, std::cos(h)};
}

Quat mul(const Quat& a, const Quat& b) {
    return {a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y, a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x,
            a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w, a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z};
}

Quat rot_y(float d) { return axis_angle(0, 1, 0, d); }
Quat rot_x(float d) { return axis_angle(1, 0, 0, d); }
Quat rot_z(float d) { return axis_angle(0, 0, 1, d); }

// Una curva cerrada por claves (fase 0 a 1), interpolada suave.
struct Key {
    float t, v;
};

template <size_t N>
float curve(const std::array<Key, N>& keys, float t) {
    t -= std::floor(t);
    for (size_t i = 0; i < N; ++i) {
        const Key& a = keys[i];
        const Key& b = i + 1 < N ? keys[i + 1] : Key{keys[0].t + 1.0f, keys[0].v};
        if (t >= a.t && t < b.t) {
            float u = (t - a.t) / (b.t - a.t);
            u = u * u * (3.0f - 2.0f * u);
            return a.v + (b.v - a.v) * u;
        }
    }
    return keys[0].v;
}

// Zancadas con salto, como Ryu sobre el agua: cada pie apoya un momento (la rodilla se dobla: el
// esfuerzo), empuja y Ratchet vuela con las piernas abiertas hasta que el otro pie cae delante.
// Una pierna con su propia fase p (0 = cae el pie delante; el otro cae en 0,5). Cadera positiva =
// muslo hacia delante; rodilla positiva = doblada; tobillo positivo = punta abajo.
const std::array<Key, 8> k_hip = {{{0.00f, 40}, {0.06f, 20}, {0.12f, -30}, {0.30f, -60},
                                   {0.48f, -45}, {0.60f, -5}, {0.78f, 70}, {0.92f, 60}}};
const std::array<Key, 8> k_knee = {{{0.00f, 30}, {0.06f, 60}, {0.12f, 15}, {0.30f, 20},
                                    {0.48f, 60}, {0.60f, 110}, {0.78f, 95}, {0.92f, 40}}};
const std::array<Key, 8> k_ankle = {{{0.00f, -5}, {0.06f, -10}, {0.12f, 30}, {0.30f, 35},
                                     {0.48f, 30}, {0.60f, 20}, {0.78f, 5}, {0.92f, -5}}};
// La pelvis se encoge al caer (dos veces por ciclo): fase de paso.
const std::array<Key, 4> k_bob = {{{0.00f, -0.15f}, {0.06f, -0.35f}, {0.15f, 0.0f}, {0.60f, 0.05f}}};

// Los huesos que mueve la zancada.
constexpr uint32_t k_stride_joints[] = {1, 3, 4, 5, 7, 8, 53, 54, 73, 74, 92, 93, 94, 98, 99, 100};
constexpr int k_stride_count = sizeof k_stride_joints / sizeof k_stride_joints[0];

float s_rest[k_stride_count][3] = {};
int s_rest_slot = -1;
bool s_rest_ok = false;

int hero_slot() {
    const gaddr moby = ref<uint32_t>(s_hero + k_moby);
    return moby != 0 ? s_mod->moby_slot_of(moby) : -1;
}

// La traslación de reposo de cada hueso respecto a su padre: los "translation" de los nodos
// joint_NNN de moby_0.glb, el modelo de Ratchet que el extractor sacó del disco del jugador en su
// carpeta de datos (port/pal/level_NN/mobys). El mod no lleva ningún dato del juego dentro.
bool read_rest_from_glb() {
    std::string data;
    if (s_mod->game_data_dir("rac2", data) <= 0 || data.empty()) {
        log("sin carpeta de datos del juego");
        return false;
    }
    char level[16];
    std::snprintf(level, sizeof level, "level_%02d", s_mod->loaded_level());
    const std::string path = data + "/port/pal/" + level + "/mobys/moby_0.glb";
    std::ifstream file(path, std::ios::binary);
    const std::string bytes((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (bytes.size() < 20) {
        log("no se pudo leer %s", path.c_str());
        return false;
    }
    const uint32_t json_length = *reinterpret_cast<const uint32_t*>(bytes.data() + 12);
    const std::string json = bytes.substr(20, json_length);
    int found = 0;
    for (int i = 0; i < k_stride_count; ++i) {
        char name[24];
        std::snprintf(name, sizeof name, "\"joint_%03u\"", k_stride_joints[i]);
        const size_t at = json.find(name);
        if (at == std::string::npos) continue;
        const size_t end = json.find('}', at);
        const size_t t = json.find("\"translation\"", at);
        if (t == std::string::npos || t > end) continue;
        const size_t open = json.find('[', t);
        if (std::sscanf(json.c_str() + open, "[%f ,%f ,%f", &s_rest[i][0], &s_rest[i][1], &s_rest[i][2]) == 3) {
            ++found;
        }
    }
    log("reposo de los huesos leído de %s: %d de %d", path.c_str(), found, k_stride_count);
    return found == k_stride_count;
}

// El esqueleto listo para la zancada: devuelve el hueco del héroe, o -1.
int stride_ready() {
    const int slot = hero_slot();
    if (slot < 0) {
        return -1;
    }
    if (slot != s_rest_slot) {
        s_rest_slot = slot;
        s_rest_ok = read_rest_from_glb();
    }
    return s_rest_ok ? slot : -1;
}

Quat stride_rotation(uint32_t joint, float phase) {
    const float a = s_amp;
    const float pelvis_tilt = 15.0f * a;
    const float right = phase, left = phase + 0.5f;  // fase de cada pierna
    auto leg = [&](uint32_t j, float p) -> Quat {
        const uint32_t base = j < 98 ? 92u : 98u;
        if (j == base) return rot_y(-(curve(k_hip, p) * a + pelvis_tilt));
        if (j == base + 1) return rot_y(curve(k_knee, p) * a);
        return rot_y(curve(k_ankle, p) * a);
    };
    // Los brazos abiertos a los lados, como Ryu: hacen fuerza para tirar del cuerpo. Van contrarios
    // a la pierna de su lado (adelante cuando ésta va atrás), en un arco horizontal; el que va
    // atrás sube y el que va delante baja.
    auto arm_cycle = [&](float p) { return std::cos(k_tau * (p - 0.38f)); };
    const float twist = 10.0f * a * std::cos(k_tau * (right - 0.38f));
    switch (joint) {
        case 1: return mul(rot_z(-0.6f * twist), rot_y(pelvis_tilt));
        case 3:
        case 4: return rot_y(10.0f * a);
        case 5: return mul(rot_z(twist), rot_y(10.0f * a));
        case 7: return rot_y(-20.0f * a);
        case 8: return rot_y(-25.0f * a);
        // Brazo derecho (-Y): bajarlo es +90° sobre X; llevarlo delante, giro negativo sobre Z
        // (el izquierdo, +Y, al revés). Comprobado en el juego: brazo contrario a la pierna.
        case 53: {
            const float c = arm_cycle(right + 0.5f);
            return mul(rot_z(-s_arm_swing * c * a), rot_x(s_arm_open + s_arm_lift * c));
        }
        case 54: return rot_z(s_elbow);
        case 73: {
            const float c = arm_cycle(left + 0.5f);
            return mul(rot_z(s_arm_swing * c * a), rot_x(-(s_arm_open + s_arm_lift * c)));
        }
        case 74: return rot_z(-s_elbow);
        case 92:
        case 93:
        case 94: return leg(joint, right);
        default: return leg(joint, left);
    }
}

// Cuánto se encoge la pierna más estirada hacia abajo en la fase `phase`, en unidades del modelo:
// el cuerpo baja eso para que ese pie pise el lodo (si no, al doblar la rodilla el pie sube y
// parece sentado en el aire). Muslo y espinilla miden lo que dicen los huesos 93 y 94 en reposo.
float leg_shortening(float phase) {
    auto length = [](int i) { return std::sqrt(s_rest[i][0] * s_rest[i][0] + s_rest[i][1] * s_rest[i][1] + s_rest[i][2] * s_rest[i][2]); };
    const float thigh = length(11), shin = length(12);  // índices de 93 y 94 en k_stride_joints
    float reach = 0.0f;
    for (const float p : {phase, phase + 0.5f}) {
        const float hip = curve(k_hip, p) * s_amp * k_deg, knee = curve(k_knee, p) * s_amp * k_deg;
        reach = std::max(reach, thigh * std::cos(hip) + shin * std::cos(knee - hip));
    }
    return thigh + shin - reach;
}

// Pone la zancada en la fase `phase` (0 a 1 un ciclo) en el héroe del hueco `slot`.
int apply_stride(int slot, float phase) {
    openrac_joint_offset joints[k_stride_count] = {};
    for (int i = 0; i < k_stride_count; ++i) {
        const uint32_t j = k_stride_joints[i];
        const Quat q = stride_rotation(j, phase);
        openrac_joint_offset& o = joints[i];
        o.joint = j;
        // El juego guarda el cuaternión de glTF con x, y, z cambiados de signo.
        o.rotation[0] = -q.x;
        o.rotation[1] = -q.y;
        o.rotation[2] = -q.z;
        o.rotation[3] = q.w;
        o.translation[0] = s_rest[i][0];
        o.translation[1] = s_rest[i][1];
        o.translation[2] = s_rest[i][2];
        if (j == 1) {
            o.translation[2] += curve(k_bob, phase * 2.0f) * s_amp;
        }
    }
    return s_mod->api().moby_set_joint_poses(s_mod->handle(), slot, joints, k_stride_count);
}

void clear_stride() {
    if (s_rest_slot >= 0) {
        s_mod->api().moby_set_joint_poses(s_mod->handle(), s_rest_slot, nullptr, 0);
    }
}

// ---------------------------------------------------------------------------------------------
// El suelo: los triángulos de colisión del juego (collision_triangles)
// ---------------------------------------------------------------------------------------------

constexpr int k_tri_max = 1024;
openrac_collision_triangle s_tris[k_tri_max];

int triangles_around(float x, float y, float z_lo, float z_hi, float r) {
    const float lo[3] = {x - r, y - r, z_lo};
    const float hi[3] = {x + r, y + r, z_hi};
    const int n = s_mod->api().collision_triangles(lo, hi, s_tris, k_tri_max);
    return std::clamp(n, 0, k_tri_max);
}

// La altura del triángulo `t` en (x, y), si (x, y) cae dentro de su planta.
bool height_at(const openrac_collision_triangle& t, float x, float y, float& h) {
    const float* a = t.corners[0];
    const float* b = t.corners[1];
    const float* c = t.corners[2];
    const float d = (b[1] - c[1]) * (a[0] - c[0]) + (c[0] - b[0]) * (a[1] - c[1]);
    if (std::fabs(d) < 1e-6f) return false;
    const float u = ((b[1] - c[1]) * (x - c[0]) + (c[0] - b[0]) * (y - c[1])) / d;
    const float v = ((c[1] - a[1]) * (x - c[0]) + (a[0] - c[0]) * (y - c[1])) / d;
    const float w = 1.0f - u - v;
    if (u < -1e-4f || v < -1e-4f || w < -1e-4f) return false;
    h = u * a[2] + v * b[2] + w * c[2];
    return true;
}

// Lo que hay bajo (x, y): el lodo y el suelo firme más alto que se puede pisar.
struct Ground {
    bool mud = false;
    bool solid = false;
    float solid_z = -1e9f;
    uint32_t solid_type = 0;  // su superficie (para el registro)
};

bool s_on_water = false;  // la carrera va por agua: líquido es cualquier fondo bajo la superficie

Ground ground_under(float x, float y, float surface, float feet_z) {
    Ground g;
    const int n = triangles_around(x, y, surface - (s_on_water ? 40.0f : 2.0f), feet_z + 2.0f, 0.25f);
    for (int i = 0; i < n; ++i) {
        const openrac_collision_triangle& t = s_tris[i];
        // Suelos: casi horizontales (el juego los guarda con la normal hacia abajo).
        if (std::fabs(t.normal[2]) < 0.5f) continue;
        float h;
        if (!height_at(t, x, y, h)) continue;
        if (s_on_water) {
            // El agua no es colisión: hay agua donde el fondo queda bajo la superficie.
            if (h < surface - 0.02f) {
                g.mud = true;
                continue;
            }
        } else if ((t.type & 0x1Fu) == k_surface_mud) {
            if (std::fabs(h - surface) < 0.5f) g.mud = true;
            continue;
        }
        // Suelo firme: por encima del lodo (uno hundido bajo la superficie es lodo para el juego)
        // y a la altura de un paso como mucho.
        if (h >= surface + 0.02f && h <= feet_z + 0.8f && h > g.solid_z) {
            g.solid = true;
            g.solid_z = h;
            g.solid_type = t.type & 0x1Fu;
        }
    }
    // Bajo el agua casi nunca hay colisión (el fondo del lago no la tiene): sin suelo firme, agua.
    if (s_on_water && !g.solid) g.mud = true;
    return g;
}

// Möller–Trumbore: el segmento p + d·s (s de 0 a 1) contra el triángulo t.
bool segment_hits(const openrac_collision_triangle& t, const float p[3], const float d[3], float& s) {
    const float* a = t.corners[0];
    const float e1[3] = {t.corners[1][0] - a[0], t.corners[1][1] - a[1], t.corners[1][2] - a[2]};
    const float e2[3] = {t.corners[2][0] - a[0], t.corners[2][1] - a[1], t.corners[2][2] - a[2]};
    const float h[3] = {d[1] * e2[2] - d[2] * e2[1], d[2] * e2[0] - d[0] * e2[2], d[0] * e2[1] - d[1] * e2[0]};
    const float det = e1[0] * h[0] + e1[1] * h[1] + e1[2] * h[2];
    if (std::fabs(det) < 1e-7f) return false;
    const float inv = 1.0f / det;
    const float q0[3] = {p[0] - a[0], p[1] - a[1], p[2] - a[2]};
    const float u = inv * (q0[0] * h[0] + q0[1] * h[1] + q0[2] * h[2]);
    if (u < 0.0f || u > 1.0f) return false;
    const float q[3] = {q0[1] * e1[2] - q0[2] * e1[1], q0[2] * e1[0] - q0[0] * e1[2], q0[0] * e1[1] - q0[1] * e1[0]};
    const float v = inv * (d[0] * q[0] + d[1] * q[1] + d[2] * q[2]);
    if (v < 0.0f || u + v > 1.0f) return false;
    s = inv * (e2[0] * q[0] + e2[1] * q[1] + e2[2] * q[2]);
    return s >= 0.0f && s <= 1.0f;
}

// Una pared entre (x, y) y (x + dx, y + dy) a la altura de las rodillas o del pecho: su normal
// horizontal en (nx, ny).
bool wall_ahead(float x, float y, float z, float dx, float dy, float& nx, float& ny) {
    const float reach = 0.35f;  // el cuerpo no es un punto
    const float len = std::sqrt(dx * dx + dy * dy);
    if (len < 1e-5f) return false;
    const float ex = dx + dx / len * reach, ey = dy + dy / len * reach;
    const int n = triangles_around(x + dx * 0.5f, y + dy * 0.5f, z - 0.2f, z + 2.0f, len + reach + 0.2f);
    float best = 2.0f;
    for (int i = 0; i < n; ++i) {
        const openrac_collision_triangle& t = s_tris[i];
        if (std::fabs(t.normal[2]) > 0.7f) continue;  // solo paredes
        for (const float up : {0.85f, 1.4f}) {  // por encima de un escalón de 0,8
            const float p[3] = {x, y, z + up};
            const float d[3] = {ex, ey, 0.0f};
            float s;
            if (segment_hits(t, p, d, s) && s < best) {
                best = s;
                const float hl = std::sqrt(t.normal[0] * t.normal[0] + t.normal[1] * t.normal[1]);
                nx = hl > 1e-5f ? t.normal[0] / hl : 0.0f;
                ny = hl > 1e-5f ? t.normal[1] / hl : 0.0f;
            }
        }
    }
    return best <= 1.0f;
}

// ---------------------------------------------------------------------------------------------
// La carrera
// ---------------------------------------------------------------------------------------------

SetStateFn s_set_state = nullptr;
bool s_set_state_looked = false;

SetStateFn set_state_fn() {
    if (!s_set_state_looked) {  // una vez por nivel
        s_set_state_looked = true;
        s_set_state = s_mod->function<SetStateFn>("SetHeroMoveState");
        const char* how = "por nombre";
        for (const LevelAddress& a : k_set_state_pal) {
            if (s_set_state == nullptr && a.level == s_mod->loaded_level()) {
                s_set_state = s_mod->function_at<SetStateFn>(a.address);
                how = "por dirección";
            }
        }
        log("SetHeroMoveState %s: %s", how, s_set_state != nullptr ? "encontrada" : "NO encontrada");
    }
    return s_set_state;
}

struct Run {
    bool active = false;
    float x = 0, y = 0, z = 0;
    float yaw = 0;
    float speed = 0;
    float phase = 0;
    uint32_t start = 0;
    uint32_t last_press = 0;
    int slot = -1;
    float scale = 0.145f;  // del modelo al mundo (hero_pose)
    uint32_t solid_ticks = 0;  // ticks seguidos sobre suelo firme (nenúfares, raíces, la orilla)
    float solid_z = 0;
    int footfall = 0;  // el último pie que cayó (fase × 2)
    bool water = false;  // por agua (si no, por lodo)
    float surface = 0;   // la altura de la superficie por la que corre
};

Run s_run;
uint32_t s_first_press = 0;  // en el lodo: la última pulsación (0: ninguna)
int s_level = -1;

int held_item() {
    openrac_held held{};
    held.size = sizeof held;
    if (s_mod->api().hero_held(&held) != OPENRAC_HOOK_OK) return -1;
    for (int i = 0; i < held.count && i < OPENRAC_HELD_MAX; ++i) {
        if (held.pieces[i].slot == 0 && held.pieces[i].part == 0) return held.pieces[i].item;
    }
    return -1;
}

void equip_wrench() {
    if (held_item() == k_item_wrench) return;
    const auto equip = s_mod->original<openrac::rac2::Item_Equip>();
    const int r = equip != nullptr ? equip(k_item_wrench) : -99;
    log("omnillave a la mano (antes objeto %d): %d", held_item(), r);
}

constexpr uint32_t k_land_ticks = 6;  // ticks sobre suelo firme antes de mirar si es la orilla

// ¿Es la orilla? Suelo firme seguido hasta 9 unidades por delante (un nenúfar o una raíz en
// medio del lodo son más pequeños, y entre unos y otros hay lodo: por encima sigue corriendo).
bool shore_ahead(float x, float y, float yaw, float surface, float z) {
    const float cx = std::cos(yaw), cy = std::sin(yaw);
    for (const float d : {1.5f, 3.0f, 4.5f, 6.0f, 7.5f, 9.0f}) {
        if (!ground_under(x + cx * d, y + cy * d, surface, z + 2.0f).solid) return false;
    }
    return true;
}

uint32_t window_ticks() {
    return static_cast<uint32_t>(s_window * k_ticks_per_second + 0.5f);
}

float s_scan = 0.0f;  // MR_SCAN
float s_force_yaw = -1000.0f;  // MR_YAW: dirección al empezar (pruebas)
void scan_shores(float cx, float cy, float surface);

void start_run(bool water) {
    const SetStateFn set_state = set_state_fn();
    const int slot = stride_ready();
    if (set_state == nullptr || slot < 0) {
        log("no se puede correr (SetHeroMoveState %s, esqueleto %d)", set_state ? "sí" : "no", slot);
        return;
    }
    openrac_pose pose{};
    pose.size = sizeof pose;
    s_mod->hero_pose(pose);
    const float* p = &ref<float>(s_hero + k_pos);
    s_run = Run{};
    s_run.active = true;
    s_run.x = p[0];
    s_run.y = p[1];
    s_run.z = p[2];
    s_run.yaw = s_force_yaw > -100.0f ? s_force_yaw : pose.rotation[2];
    s_run.yaw = std::atan2(std::sin(s_run.yaw), std::cos(s_run.yaw));
    s_run.start = s_tick;
    s_run.last_press = s_tick;
    s_run.slot = slot;
    s_run.water = water;
    s_run.surface = ref<float>(s_hero + (water ? k_water_z : k_sink_z));
    s_on_water = water;
    if (pose.scale > 0.01f) s_run.scale = pose.scale;
    set_state(k_state_idle, 1);  // fuera del hundimiento: el juego ya no lo cuenta
    if (s_verbose) {
        const int n = triangles_around(p[0], p[1], p[2] - 3.0f, p[2] + 3.0f, 1.5f);
        log("triángulos alrededor: %d", n);
        for (int i = 0; i < n && i < 24; ++i) {
            const openrac_collision_triangle& t = s_tris[i];
            float h = 0;
            const bool in = height_at(t, p[0], p[1], h);
            log("  tri %d tipo 0x%X moby %d n=(%.2f,%.2f,%.2f) a=(%.1f,%.1f,%.2f) dentro=%d h=%.2f", i, t.type, t.moby,
                t.normal[0], t.normal[1], t.normal[2], t.corners[0][0], t.corners[0][1], t.corners[0][2], in ? 1 : 0, h);
        }
    }
    if (s_scan > 0.0f) scan_shores(p[0], p[1], ref<float>(s_hero + k_sink_z));
    log("¡a correr%s! t=%u entrada %d pos=(%.2f,%.2f,%.2f) yaw=%.2f superficie=%.2f", water ? " por el agua" : "",
        s_tick, ref<int32_t>(s_hero + k_escapes), p[0], p[1], p[2], s_run.yaw, s_run.surface);
}

// Le devuelve el héroe al juego. Con `fall`, cayendo justo bajo la superficie del lodo: el juego
// lo mete otra vez en el hundimiento y suma una entrada. Sin él, de pie en (x, y, z).
uint32_t s_hide_until = 0;  // tras llegar a tierra: las últimas X del machaque no le hacen saltar

void end_run(bool fall, float z, const char* why) {
    s_run.active = false;
    if (!fall) s_hide_until = s_tick + window_ticks();
    s_first_press = 0;
    clear_stride();
    float* p = &ref<float>(s_hero + k_pos);
    float* v = &ref<float>(s_hero + k_vel);
    p[0] = s_run.x;
    p[1] = s_run.y;
    p[2] = z;
    v[0] = v[1] = 0.0f;
    v[2] = fall ? -0.05f : 0.0f;
    if (const SetStateFn set_state = set_state_fn()) {
        set_state(fall ? k_state_fall : k_state_idle, 1);
    }
    log("fin de la carrera t=%u (%s): %u ticks, pos=(%.2f,%.2f,%.2f)", s_tick, why, s_tick - s_run.start,
        s_run.x, s_run.y, z);
}

// ¿Suelo firme bajo el cuerpo o a un paso (0,3 a 0,9 unidades alrededor)? Si lo hay, lleva el
// héroe al punto más cercano y deja su altura en r.solid_z.
bool solid_near(Run& r, float surface) {
    for (const float d : {0.0f, 0.3f, 0.6f, 0.9f}) {
        for (int k = 0; k < (d == 0.0f ? 1 : 8); ++k) {
            const float a = static_cast<float>(k) * k_tau / 8.0f;
            const float x = r.x + d * std::cos(a), y = r.y + d * std::sin(a);
            const Ground g = ground_under(x, y, surface, r.z + 0.5f);
            if (g.solid) {
                r.x = x;
                r.y = y;
                r.solid_z = g.solid_z;
                return true;
            }
        }
    }
    return false;
}

// El salto (X + cuadrado corriendo, como el de Ryu): le devuelve el héroe al juego en su doble
// salto, con su animación y su sonido, y el impulso hacia donde corre. Lo de después es del juego:
// caer en suelo firme, o otra vez en el lodo (una entrada más, como al dejar de machacar).
float s_jump_up = 0.3f;    // MR_JUMP_UP: hacia arriba al salir, en unidades por tick
float s_jump_fwd = 0.16f;  // MR_JUMP_FWD: hacia delante
uint32_t s_jump_hold = 25;  // MR_JUMP_HOLD: ticks que mantiene el impulso hacia delante (lo que sube)
uint32_t s_jump_start = 0;
uint32_t s_jump_until = 0;  // mientras, cuadrado no llega al juego (ni su golpe en el aire)
float s_jump_dx = 0, s_jump_dy = 0;

void jump_from_run(float surface) {
    Run& r = s_run;
    r.active = false;
    s_first_press = 0;
    clear_stride();
    float* p = &ref<float>(s_hero + k_pos);
    float* v = &ref<float>(s_hero + k_vel);
    p[0] = r.x;
    p[1] = r.y;
    p[2] = std::max(r.z, surface + s_sink);
    s_jump_dx = std::cos(r.yaw) * s_jump_fwd;
    s_jump_dy = std::sin(r.yaw) * s_jump_fwd;
    if (const SetStateFn set_state = set_state_fn()) {
        set_state(k_state_double_jump, 1);
    }
    v[0] = s_jump_dx;
    v[1] = s_jump_dy;
    v[2] = s_jump_up;
    s_jump_start = s_tick;
    s_jump_until = s_tick + 50;
    s_hide_until = s_tick + window_ticks();
    log("¡salto! t=%u desde (%.2f,%.2f,%.2f) yaw=%.2f tras %u ticks corriendo", s_tick, p[0], p[1], p[2], r.yaw,
        s_tick - r.start);
}

// Durante el salto, después de la actualización del juego: mantiene el impulso los primeros ticks
// y lo apunta en el registro.
void watch_jump() {
    if (s_jump_start == 0 || s_tick > s_jump_until) return;
    float* v = &ref<float>(s_hero + k_vel);
    if (s_tick - s_jump_start < s_jump_hold) {
        v[0] = s_jump_dx;
        v[1] = s_jump_dy;
    }
    if (s_verbose || (s_tick - s_jump_start) % 5 == 0) {
        const float* p = &ref<float>(s_hero + k_pos);
        log("salta t=%u estado=0x%X pos=(%.2f,%.2f,%.2f) v=(%.3f,%.3f,%.3f)", s_tick, ref<int32_t>(s_hero + k_state),
            p[0], p[1], p[2], v[0], v[1], v[2]);
    }
}

// Un tick de carrera, en lugar de la actualización del héroe del juego.
void run_tick(uint32_t presses, uint32_t combos) {
    Run& r = s_run;
    if (presses > 0) r.last_press = s_tick;
    const float surface = r.surface;
    if (combos > 0 && ref<int32_t>(s_hero + k_health) > 0) {
        jump_from_run(surface);
        return;
    }
    if (ref<int32_t>(s_hero + k_health) <= 0) {
        end_run(true, surface - 0.05f, "sin vida");
        return;
    }
    if (s_tick - r.last_press > window_ticks()) {
        if (r.solid_ticks > 0) {
            end_run(false, r.solid_z, "se para en suelo firme");
        } else if (solid_near(r, surface)) {
            // Junto a un bordillo: hundirlo ahí lo dejaría metido dentro de la losa. Sube encima.
            end_run(false, r.solid_z, "se para junto a un bordillo");
        } else {
            // En el lodo, justo bajo la superficie: el juego lo hunde y cuenta una entrada. En el
            // agua, algo más abajo: el juego lo pone a nadar.
            end_run(true, surface - (r.water ? 0.4f : 0.05f), "deja de machacar");
        }
        return;
    }

    // Hacia dónde: el stick respecto a la cámara; sin stick, recto hacia donde mira.
    float want = r.yaw;
    const float mag = std::sqrt(s_stick_x * s_stick_x + s_stick_y * s_stick_y);
    float cam[3];
    if (mag > 0.25f && s_mod->camera_position(cam)) {
        float fx = r.x - cam[0], fy = r.y - cam[1];
        const float fl = std::sqrt(fx * fx + fy * fy);
        if (fl > 1e-3f) {
            fx /= fl;
            fy /= fl;
            // La derecha de la cámara: delante girado -90°.
            const float rx = fy, ry = -fx;
            want = std::atan2(fy * s_stick_y + ry * s_stick_x, fx * s_stick_y + rx * s_stick_x);
        }
    }
    float turn = want - r.yaw;
    while (turn > 3.14159265f) turn -= k_tau;
    while (turn < -3.14159265f) turn += k_tau;
    const float max_turn = 0.12f;  // radianes por tick: le cuesta girar en el lodo
    r.yaw += std::clamp(turn, -max_turn, max_turn);
    // Siempre entre -pi y pi: el juego construye su matriz con senos y cosenos rápidos que solo
    // valen ahí (fuera, el modelo de Ratchet se estira y se destroza).
    while (r.yaw > 3.14159265f) r.yaw -= k_tau;
    while (r.yaw < -3.14159265f) r.yaw += k_tau;

    // Velocidad: arranca poco a poco.
    r.speed = std::min(s_speed, r.speed + s_speed / 12.0f);
    float dx = std::cos(r.yaw) * r.speed, dy = std::sin(r.yaw) * r.speed;
    float nx, ny;
    for (int i = 0; i < 2 && wall_ahead(r.x, r.y, r.z, dx, dy, nx, ny); ++i) {
        // Resbala por la pared: quita lo que va contra ella (la normal puede venir hacia dentro).
        float into = dx * nx + dy * ny;
        if (into > 0.0f) {
            nx = -nx;
            ny = -ny;
            into = -into;
        }
        dx -= into * nx;
        dy -= into * ny;
        if (i == 1) dx = dy = 0.0f;
    }

    // Lo que pisa: suelo firme (sigue corriendo por encima; si dura, es la orilla) o lodo.
    const Ground g = ground_under(r.x + dx, r.y + dy, surface, r.z);
    if (!g.mud && !g.solid) {
        // Ni lodo ni suelo (el borde del mapa, un hueco): no avanza por ahí.
        dx = dy = 0.0f;
    }
    r.x += dx;
    r.y += dy;
    if (g.solid) {
        if (r.solid_ticks == 0) {
            log("pisa suelo firme t=%u tipo %u a %.2f en (%.2f,%.2f)", s_tick, g.solid_type, g.solid_z, r.x, r.y);
        }
        ++r.solid_ticks;
        r.solid_z = g.solid_z;
        r.z += (g.solid_z - r.z) * 0.6f;
        if (r.solid_ticks >= k_land_ticks && shore_ahead(r.x, r.y, r.yaw, surface, g.solid_z)) {
            end_run(false, g.solid_z, "tierra firme");
            return;
        }
    } else if (g.mud) {
        r.solid_ticks = 0;
        r.z += (surface + s_sink - r.z) * 0.3f;  // sube a la superficie al empezar
    }

    // La zancada, más rápida cuanto más corre: un salto cada s_step segundos.
    const float pace = std::max(0.35f, r.speed / s_speed);
    r.phase += 0.5f / s_step / k_ticks_per_second * pace;
    // El vuelo: apoya una fracción s_contact de cada salto y el resto va por el aire, en arco.
    const float step = r.phase * 2.0f - std::floor(r.phase * 2.0f);
    // Cada vez que un pie cae en el lodo, la pisada (con un tono algo distinto cada vez).
    const int footfall = static_cast<int>(std::floor(r.phase * 2.0f));
    if (footfall != r.footfall) {
        r.footfall = footfall;
        const int* sounds = r.water && s_water_sound_count > 0 ? s_water_sounds : s_step_sounds;
        const int count = r.water && s_water_sound_count > 0 ? s_water_sound_count : s_step_sound_count;
        if (g.mud && !g.solid && count > 0) {
            const float pitch = 0.92f + 0.16f * static_cast<float>((s_tick * 2654435761u) >> 24) / 255.0f;
            const int which = ((footfall % count) + count) % count;
            s_mod->sound_play(sounds[which], s_step_volume, pitch);
        }
    }
    float lift = 0.0f;
    if (step > s_contact) {
        lift = s_hop * std::sin(3.14159265f * (step - s_contact) / (1.0f - s_contact));
    }

    openrac_pose pose{};
    pose.size = sizeof pose;
    pose.position[0] = r.x;
    pose.position[1] = r.y;
    pose.position[2] = r.z + lift - leg_shortening(r.phase) * r.scale;
    pose.rotation[2] = r.yaw;
    pose.scale = 1.0f;
    pose.velocity[0] = dx * k_ticks_per_second;
    pose.velocity[1] = dy * k_ticks_per_second;
    pose.seq = s_base_seq;
    pose.anim_speed = 1.0f;
    pose.flags = OPENRAC_POSE_ON_GROUND;
    const bool posed = s_mod->hero_set_pose(pose);
    const int strided = apply_stride(r.slot, r.phase);
    if (s_verbose) {
        float j0[3] = {}, j1[3] = {}, j94[3] = {}, j100[3] = {};
        s_mod->api().moby_joint_position(r.slot, 0, j0);
        s_mod->api().moby_joint_position(r.slot, 1, j1);
        s_mod->api().moby_joint_position(r.slot, 94, j94);
        s_mod->api().moby_joint_position(r.slot, 100, j100);
        openrac_pose now{};
        now.size = sizeof now;
        s_mod->hero_pose(now);
        log("dibujo t=%u z=%.2f raiz=%.2f pelvis=%.2f tobillos=%.2f/%.2f seq=%u frame=%u escala=%.3f", s_tick, r.z, j0[2],
            j1[2], j94[2], j100[2], now.seq, now.frame, now.scale);
    }
    if (s_verbose || (s_tick - r.start) % 25 == 0) {
        log("corre t=%u pos=(%.2f,%.2f,%.2f) yaw=%.2f vel=%.3f stick=(%.2f,%.2f) lodo=%d pose=%d zancada=%d estado=0x%X",
            s_tick, r.x, r.y, r.z, r.yaw, r.speed, s_stick_x, s_stick_y, g.mud ? 1 : 0, posed ? 1 : 0, strided,
            ref<int32_t>(s_hero + k_state));
    }
}

// Depuración (MR_SCAN=radio): busca orillas pisables alrededor del lodo, en una rejilla de 1 unidad.

void scan_shores(float cx, float cy, float surface) {
    const int r = static_cast<int>(s_scan);
    int found = 0;
    for (int iy = -r; iy <= r && found < 300; iy += 2) {
        for (int ix = -r; ix <= r && found < 300; ix += 2) {
            const float x = cx + static_cast<float>(ix), y = cy + static_cast<float>(iy);
            const Ground g = ground_under(x, y, surface, surface);
            if (!g.solid) continue;
            // ¿Lodo a un paso, y suelo firme también a 2 y 3 pasos hacia el otro lado (una orilla)?
            for (const auto& d : {std::array<float, 2>{1, 0}, {-1, 0}, {0, 1}, {0, -1}}) {
                const Ground n = ground_under(x + d[0], y + d[1], surface, surface);
                bool deep = n.mud && !n.solid;
                for (const float k : {2.0f, 3.0f, 5.0f, 8.0f}) {
                    if (deep) deep = ground_under(x - k * d[0], y - k * d[1], surface, g.solid_z + 1.0f).solid;
                }
                if (deep) {
                    log("orilla en (%.1f, %.1f) suelo %.2f, lodo hacia (%.0f, %.0f)", x, y, g.solid_z, d[0], d[1]);
                    ++found;
                    break;
                }
            }
        }
    }
    log("barrido de orillas: %d", found);
}

// Después de la actualización del juego: ¿machaca X mientras se hunde?
void watch_mud(uint32_t presses) {
    const int32_t state = ref<int32_t>(s_hero + k_state);
    const int32_t entries = ref<int32_t>(s_hero + k_escapes);
    const bool alive = ref<int32_t>(s_hero + k_health) > 0;
    const bool in_mud = state == k_state_mud_sink && entries < k_escapes_max && alive;
    // En el agua (como Ryu): X sola no salta, la machaca para correr; X + cuadrado es su salto.
    const bool in_water = (state == k_state_water_still || state == k_state_water_swim) && alive;
    // Sin SetHeroMoveState en este planeta no hay carrera: el mando, tal cual (X sola salta).
    const bool can_run = (in_mud || in_water) && set_state_fn() != nullptr;
    s_water_combo = in_water;
    // Su salto de escape lo sustituye la carrera.
    if (!can_run && s_tick < s_hide_until && presses > 0) s_hide_until = s_tick + window_ticks();
    s_hide_cross = can_run || s_tick < s_hide_until;
    s_hide_square = s_tick <= s_jump_until;
    if (!can_run) {
        s_first_press = 0;
        return;
    }
    for (uint32_t i = 0; i < presses; ++i) {
        if (s_first_press != 0 && s_tick - s_first_press <= window_ticks()) {
            start_run(in_water);
            return;
        }
        s_first_press = s_tick;
        log("primera X en %s t=%u (entrada %d)", in_water ? "el agua" : "el lodo", s_tick, entries);
        equip_wrench();
    }
}

// ---------------------------------------------------------------------------------------------
// Registro y laboratorio
// ---------------------------------------------------------------------------------------------

int32_t s_last_state = -1;
int32_t s_last_entries = -1;
bool s_held_watch = false;
std::string s_held_last;
int s_pose_mode = 0;
float s_lab_phase = 0.0f;
uint32_t s_lab_start = 0;

void log_status(const char* why) {
    const float* p = &ref<float>(s_hero + k_pos);
    const float* v = &ref<float>(s_hero + k_vel);
    log("%s t=%u nivel=%d estado=0x%X vida=%d entradas=%d ticks_estado=%d | pos=(%.2f,%.2f,%.2f) "
        "v=(%.3f,%.3f,%.3f) | lodo=%.2f agua=%.2f suelo=%d",
        why, s_tick, s_mod->loaded_level(), ref<int32_t>(s_hero + k_state), ref<int32_t>(s_hero + k_health),
        ref<int32_t>(s_hero + k_escapes), ref<int32_t>(s_hero + k_ticks_in_state), p[0], p[1], p[2], v[0], v[1],
        v[2], ref<float>(s_hero + k_sink_z), ref<float>(s_hero + k_water_z), ref<int16_t>(s_hero + k_ground_type));
}

void watch_log() {
    const int32_t state = ref<int32_t>(s_hero + k_state);
    const int32_t entries = ref<int32_t>(s_hero + k_escapes);
    if (state != s_last_state || entries != s_last_entries) {
        char why[48];
        std::snprintf(why, sizeof why, "estado 0x%X->0x%X", s_last_state, state);
        s_last_state = state;
        s_last_entries = entries;
        log_status(why);
    } else if (s_verbose && state == k_state_mud_sink) {
        log_status("lodo");
    }
    if (s_held_watch) {
        openrac_held held{};
        held.size = sizeof held;
        if (s_mod->api().hero_held(&held) == OPENRAC_HOOK_OK) {
            std::string now;
            for (int i = 0; i < held.count && i < OPENRAC_HELD_MAX; ++i) {
                char b[64];
                std::snprintf(b, sizeof b, "[r%d p%d obj %d clase %d]", held.pieces[i].slot, held.pieces[i].part,
                              held.pieces[i].item, held.pieces[i].oclass);
                now += b;
            }
            if (now != s_held_last) {
                s_held_last = now;
                log("encima t=%u %s", s_tick, now.c_str());
            }
        }
    }
}

// MR_POSE=3: salta en el sitio con la zancada de la carrera (para mirarla de perfil en tierra).
float s_lab_x = 0, s_lab_y = 0, s_lab_z = 0, s_lab_yaw = 0, s_lab_scale = 0.145f, s_lab_run_phase = 0;
bool s_lab_hop_ready = false;

void lab_hop() {
    const int slot = stride_ready();
    if (slot < 0) return;
    if (!s_lab_hop_ready) {
        openrac_pose pose{};
        pose.size = sizeof pose;
        s_mod->hero_pose(pose);
        s_lab_x = pose.position[0];
        s_lab_y = pose.position[1];
        s_lab_z = pose.position[2];
        s_lab_yaw = pose.rotation[2];
        if (pose.scale > 0.01f) s_lab_scale = pose.scale;
        s_lab_hop_ready = true;
    }
    s_lab_run_phase += 0.5f / s_step / k_ticks_per_second;
    const float step = s_lab_run_phase * 2.0f - std::floor(s_lab_run_phase * 2.0f);
    const float lift = step > s_contact ? s_hop * std::sin(3.14159265f * (step - s_contact) / (1.0f - s_contact)) : 0.0f;
    openrac_pose pose{};
    pose.size = sizeof pose;
    pose.position[0] = s_lab_x;
    pose.position[1] = s_lab_y;
    pose.position[2] = s_lab_z + lift - leg_shortening(s_lab_run_phase) * s_lab_scale;
    pose.rotation[2] = s_lab_yaw;
    pose.scale = 1.0f;
    pose.seq = s_base_seq;
    pose.anim_speed = 1.0f;
    pose.flags = OPENRAC_POSE_ON_GROUND;
    s_mod->hero_set_pose(pose);
    apply_stride(slot, s_lab_run_phase);
}

void lab_tick() {
    if (s_pose_mode == 0 || s_pose_mode == 3 || s_tick < s_lab_start) return;
    const int slot = stride_ready();
    if (slot < 0) return;
    const float phase = s_pose_mode == 2 ? s_lab_phase + s_hz * static_cast<float>(s_tick) / k_ticks_per_second
                                         : s_lab_phase;
    apply_stride(slot, phase);
}

template <class Original>
void hero_update(Original& original) {
    s_pads_since_update = 0;
    const uint32_t presses = take_presses();
    const uint32_t combos = s_combo_presses;
    s_combo_presses = 0;
    if (s_mod->loaded_level() != s_level) {
        s_level = s_mod->loaded_level();
        s_run = Run{};
        s_jump_start = s_jump_until = 0;
        s_first_press = 0;
        s_rest_slot = -1;
        s_set_state_looked = false;
    }
    if (s_run.active) {
        s_hide_cross = true;
        s_hide_square = true;
        run_tick(presses, combos);
        if (!s_run.active) {
            s_hide_cross = s_tick < s_hide_until;
            s_hide_square = s_tick <= s_jump_until;
        }
        return;
    }
    if (s_pose_mode == 3 && s_tick >= s_lab_start && s_lab_start > 0) {
        lab_hop();
        return;
    }
    original();
    watch_jump();
    watch_mud(presses);
    lab_tick();
}

void load(openrac::Mod& mod) {
    if (mod.game() != "rac2") {
        throw openrac::Error("este mod es para Ratchet & Clank 2: Going Commando");
    }
    if (mod.version() != std::string("pal")) {
        throw openrac::Error("por ahora solo el disco PAL");
    }
    if (mod.api().api_minor < 35) {
        throw openrac::Error("hace falta OpenRAC con la API 1.35 o más nueva");
    }
    s_mod = &mod;
    s_hero = k_hero_pal;
    s_window = env_float("MR_WINDOW", 0.35f);
    s_speed = env_float("MR_SPEED", s_speed);
    s_hz = env_float("MR_HZ", 1.72f);
    s_step = env_float("MR_STEP", s_step);
    s_hop = env_float("MR_HOP", s_hop);
    s_contact = env_float("MR_CONTACT", 0.2f);
    s_amp = env_float("MR_AMP", 1.0f);
    s_sink = env_float("MR_SINK", 0.2f);
    s_arm_open = env_float("MR_ARM_OPEN", s_arm_open);
    s_arm_swing = env_float("MR_ARM_SWING", s_arm_swing);
    s_arm_lift = env_float("MR_ARM_LIFT", s_arm_lift);
    s_elbow = env_float("MR_ELBOW", s_elbow);
    s_step_volume = env_float("MR_VOL", 1.0f);
    s_jump_up = env_float("MR_JUMP_UP", s_jump_up);
    s_jump_fwd = env_float("MR_JUMP_FWD", s_jump_fwd);
    s_jump_hold = static_cast<uint32_t>(env_float("MR_JUMP_HOLD", static_cast<float>(s_jump_hold)));
    auto load_sounds = [&](const char* prefix, int* ids, int& count) {
        for (const char* number : {"1", "2", "3", "4", ""}) {
            if (!mod.has_sounds() || count >= 4) break;
            if (count > 0 && *number == 0) break;
            for (const char* ext : {".ogg", ".wav"}) {
                const std::string name = std::string(prefix) + number + ext;
                const int id = mod.sound_load(name);
                if (id >= 0) {
                    ids[count++] = id;
                    log("sonido de pisada: %s", name.c_str());
                    break;
                }
            }
        }
    };
    load_sounds("pisada", s_step_sounds, s_step_sound_count);
    load_sounds("agua", s_water_sounds, s_water_sound_count);
    s_base_seq = static_cast<uint32_t>(env_float("MR_SEQ", 0));
    s_verbose = env_float("MR_LOG", 0) != 0;
    s_scan = env_float("MR_SCAN", 0);
    s_force_yaw = env_float("MR_YAW", -1000.0f);
    s_held_watch = env_float("MR_HELD", 0) != 0;
    s_pose_mode = static_cast<int>(env_float("MR_POSE", 0));
    s_lab_phase = env_float("MR_PHASE", 0.0f);
    s_lab_start = static_cast<uint32_t>(env_float("MR_START", 0));

    mod.hook<openrac::rac2::Hero_Update>([](auto original) { hero_update(original); });
    // Sin cambiar nada: solo para poder llamar a Item_Equip del juego desde el mod.
    mod.hook<openrac::rac2::Item_Equip>([](auto original, int32_t id) { return original(id); });
    mod.on_pad([](int port, uint8_t* report, int size) { on_pad(port, report, size); });
    mod.on_frame([] {
        ++s_tick;
        if (s_mod->loaded_level() >= 0) watch_log();
    });
    log("listo (PAL): ventana %.2f s, velocidad %.3f, salto cada %.2f s de %.2f", s_window, s_speed, s_step, s_hop);
}

}  // namespace

OPENRAC_MOD_CPP("rac2-mud-run", "1.0.0", load)
