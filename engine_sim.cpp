// engine_sim.cpp - Laboratorio didatico AUTOCONTIDO (nenhum processo externo e tocado).
// Compilar: g++ -std=c++17 -O2 engine_sim.cpp -o engine_sim
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <limits>
#include <sstream>
#include <stdexcept>
#include <string>

// =============================================================================
// Matematica basica: Vec3 e Mat4 (row-major, convencao mao-direita, olhando -Z)
// =============================================================================
struct Vec3 {
    float x{}, y{}, z{};
    Vec3 operator+(const Vec3& o) const { return {x + o.x, y + o.y, z + o.z}; }
    Vec3 operator-(const Vec3& o) const { return {x - o.x, y - o.y, z - o.z}; }
    Vec3 operator*(float s)       const { return {x * s, y * s, z * s}; }
};
float dot(const Vec3& a, const Vec3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3 cross(const Vec3& a, const Vec3& b) {
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3 normalize(const Vec3& v) {
    float l = std::sqrt(dot(v, v));
    return l > 1e-8f ? v * (1.0f / l) : Vec3{};
}

struct Mat4 { float m[4][4]{}; };

// Multiplica ponto (w=1) por matriz e devolve clip-space (x,y,z,w).
std::array<float, 4> mul(const Mat4& M, const Vec3& p) {
    std::array<float, 4> r{};
    for (int i = 0; i < 4; ++i)
        r[i] = M.m[i][0] * p.x + M.m[i][1] * p.y + M.m[i][2] * p.z + M.m[i][3];
    return r;
}
Mat4 multiply(const Mat4& A, const Mat4& B) {
    Mat4 R;
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            for (int k = 0; k < 4; ++k) R.m[i][j] += A.m[i][k] * B.m[k][j];
    return R;
}

// ---- Camera: yaw/pitch (graus) -> direcao -> ViewMatrix (lookAt) ------------
constexpr float kPi = 3.14159265358979f;
constexpr float deg2rad(float d) { return d * kPi / 180.0f; }

Vec3 forwardFromYawPitch(float yawDeg, float pitchDeg) {
    float y = deg2rad(yawDeg), p = deg2rad(pitchDeg);
    // yaw=0,pitch=0 -> olha para -Z
    return normalize({std::sin(y) * std::cos(p), std::sin(p), -std::cos(y) * std::cos(p)});
}

Mat4 lookAt(const Vec3& eye, const Vec3& fwd, const Vec3& worldUp = {0, 1, 0}) {
    Vec3 r = normalize(cross(fwd, worldUp));  // eixo direito
    Vec3 u = cross(r, fwd);                   // eixo cima
    Mat4 V;
    V.m[0][0] = r.x;    V.m[0][1] = r.y;    V.m[0][2] = r.z;    V.m[0][3] = -dot(r, eye);
    V.m[1][0] = u.x;    V.m[1][1] = u.y;    V.m[1][2] = u.z;    V.m[1][3] = -dot(u, eye);
    V.m[2][0] = -fwd.x; V.m[2][1] = -fwd.y; V.m[2][2] = -fwd.z; V.m[2][3] =  dot(fwd, eye);
    V.m[3][3] = 1.0f;
    return V;
}

Mat4 perspective(float fovYDeg, float aspect, float zn, float zf) {
    float f = 1.0f / std::tan(deg2rad(fovYDeg) * 0.5f);
    Mat4 P;
    P.m[0][0] = f / aspect;
    P.m[1][1] = f;
    P.m[2][2] = (zf + zn) / (zn - zf);
    P.m[2][3] = (2 * zf * zn) / (zn - zf);
    P.m[3][2] = -1.0f;
    return P;
}

// Projeta ponto do mundo para pixels. Retorna false se estiver atras da camera.
bool worldToScreen(const Mat4& viewProj, const Vec3& world, int w, int h, float& sx, float& sy) {
    auto c = mul(viewProj, world);
    if (c[3] <= 0.0001f) return false;
    float nx = c[0] / c[3], ny = c[1] / c[3];   // NDC [-1,1]
    sx = (nx * 0.5f + 0.5f) * w;
    sy = (1.0f - (ny * 0.5f + 0.5f)) * h;      // Y de tela cresce para baixo
    return true;
}

// =============================================================================
// Memoria simulada: arena PROPRIA do programa com enderecos virtuais ilustrativos.
// =============================================================================
class SimulatedMemory {
public:
    static constexpr std::uint32_t kBase = 0x00400000;
    template <typename T> T read(std::uint32_t addr) const {
        check(addr, sizeof(T)); T v; std::memcpy(&v, &arena_[addr - kBase], sizeof(T)); return v;
    }
    template <typename T> void write(std::uint32_t addr, const T& v) {
        check(addr, sizeof(T)); std::memcpy(&arena_[addr - kBase], &v, sizeof(T));
    }
private:
    void check(std::uint32_t a, std::size_t n) const {
        if (a < kBase || a - kBase + n > arena_.size()) throw std::out_of_range("endereco fora da arena");
    }
    std::array<std::uint8_t, 512> arena_{};
};

// Layout ilustrativo de uma entidade na arena (como uma struct documentada).
constexpr std::uint32_t kEntityBase    = SimulatedMemory::kBase + 0x000040;
constexpr std::uint32_t kOffPosX       = 0x00;   // float
constexpr std::uint32_t kOffPosY       = 0x04;   // float
constexpr std::uint32_t kOffPosZ       = 0x08;   // float
constexpr std::uint32_t kOffMoveSpeed  = 0x0C;   // float (unidades/s)
constexpr std::uint32_t kOffBalance    = 0x10;   // int64 centavos

// =============================================================================
// Item 3: Transform XYZ lido/escrito por endereco + offset
// =============================================================================
Vec3 readPosition(const SimulatedMemory& m, std::uint32_t base) {
    return {m.read<float>(base + kOffPosX), m.read<float>(base + kOffPosY), m.read<float>(base + kOffPosZ)};
}
void writePosition(SimulatedMemory& m, std::uint32_t base, const Vec3& p) {
    m.write<float>(base + kOffPosX, p.x);
    m.write<float>(base + kOffPosY, p.y);
    m.write<float>(base + kOffPosZ, p.z);
}

// =============================================================================
// Item 2: Game loop com TimeScale (dt fixo * escala; 0 = pausa, 0.5 = slow-mo, 2 = acelerado)
// =============================================================================
struct GameClock {
    float timeScale = 1.0f;
    float scaledDt(float realDt) const { return realDt * timeScale; }
};

// =============================================================================
// Item 4: Economia virtual em centavos (int64 = sem erro de ponto flutuante)
// =============================================================================
using Cents = std::int64_t;
std::string fmtMoney(Cents c) {
    std::ostringstream os;
    os << (c < 0 ? "-" : "") << "R$ " << std::llabs(c) / 100 << ','
       << std::setfill('0') << std::setw(2) << std::llabs(c) % 100;
    return os.str();
}
class Wallet {
public:
    explicit Wallet(Cents initial = 0) : playerBalance_(initial) {}
    Cents balance() const { return playerBalance_; }
    bool add(Cents a) {
        if (a <= 0 || playerBalance_ > std::numeric_limits<Cents>::max() - a) return false;
        playerBalance_ += a; return true;
    }
    bool subtract(Cents a) {
        if (a <= 0 || a > playerBalance_) return false;
        playerBalance_ -= a; return true;
    }
private:
    Cents playerBalance_;
};
bool saveBalance(const std::string& path, Cents b) {
    std::ofstream f(path); if (!f) return false; f << "playerBalanceCents=" << b << '\n'; return true;
}
bool loadBalance(const std::string& path, Cents& out) {
    std::ifstream f(path); std::string key;
    return f && std::getline(f, key, '=') && key == "playerBalanceCents" && (f >> out);
}

// =============================================================================
// Demonstracao
// =============================================================================
static void title(const char* t) { std::cout << "\n=== " << t << " ===\n"; }

int main() {
    std::cout << std::fixed << std::setprecision(3);
    SimulatedMemory mem;

    // ---- Estado inicial da entidade na arena -------------------------------
    writePosition(mem, kEntityBase, {0.0f, 0.0f, -10.0f});
    mem.write<float>(kEntityBase + kOffMoveSpeed, 5.0f);   // 5 u/s
    mem.write<Cents>(kEntityBase + kOffBalance, 10'000);   // R$ 100,00

    // ---- Item 3: leitura/escrita de Transform ------------------------------
    title("3) Transform XYZ por endereco + offset");
    std::cout << std::hex << "Base da entidade (ilustrativo): 0x" << kEntityBase
              << "  | PosX em 0x" << kEntityBase + kOffPosX << std::dec << "\n";
    Vec3 p = readPosition(mem, kEntityBase);
    std::cout << "Posicao lida:   (" << p.x << ", " << p.y << ", " << p.z << ")\n";
    writePosition(mem, kEntityBase, {2.0f, 1.0f, -12.0f});
    p = readPosition(mem, kEntityBase);
    std::cout << "Posicao nova:   (" << p.x << ", " << p.y << ", " << p.z << ")\n";

    // ---- Item 2: TimeScale -------------------------------------------------
    title("2) Game loop com TimeScale / multiplicador de velocidade");
    GameClock clock;
    const float realDt = 1.0f / 60.0f;
    for (float scale : {1.0f, 0.5f, 2.0f, 0.0f}) {
        clock.timeScale = scale;
        Vec3 pos{0, 0, 0};
        float speed = mem.read<float>(kEntityBase + kOffMoveSpeed);
        for (int frame = 0; frame < 60; ++frame)           // 1s real a 60 FPS
            pos.x += speed * clock.scaledDt(realDt);       // mover ao longo de +X
        std::cout << "TimeScale " << std::setw(5) << scale << " -> deslocamento em 1s real: " << pos.x << " u\n";
    }
    // Multiplicador direto na variavel de velocidade (alternativa ao TimeScale)
    mem.write<float>(kEntityBase + kOffMoveSpeed, mem.read<float>(kEntityBase + kOffMoveSpeed) * 1.5f);
    std::cout << "Velocidade apos x1.5: " << mem.read<float>(kEntityBase + kOffMoveSpeed) << " u/s\n";

    // ---- Item 1: Camera, ViewMatrix e projecao -----------------------------
    title("1) Camera: yaw/pitch -> ViewMatrix -> world-to-screen");
    Vec3 camPos{0.0f, 1.7f, 0.0f};
    float yaw = 0.0f, pitch = 0.0f;
    const int W = 1280, H = 720;
    Mat4 proj = perspective(70.0f, float(W) / H, 0.1f, 1000.0f);
    Vec3 target = readPosition(mem, kEntityBase);          // entidade local da simulacao

    for (float y : {0.0f, 10.0f, -10.0f, 180.0f}) {
        yaw = y;
        Vec3 fwd = forwardFromYawPitch(yaw, pitch);
        Mat4 view = lookAt(camPos, fwd);
        Mat4 viewProj = multiply(proj, view);
        float sx, sy;
        std::cout << "yaw=" << std::setw(6) << yaw << " fwd=(" << fwd.x << "," << fwd.y << "," << fwd.z << ") ";
        if (worldToScreen(viewProj, target, W, H, sx, sy))
            std::cout << "-> tela (" << sx << ", " << sy << ")\n";
        else
            std::cout << "-> alvo atras da camera (nao desenhado)\n";
    }

    // ---- Item 4: Economia --------------------------------------------------
    title("4) Economia virtual");
    const std::uint32_t balAddr = kEntityBase + kOffBalance;
    Wallet wallet(mem.read<Cents>(balAddr));
    std::cout << "Saldo inicial: " << fmtMoney(wallet.balance()) << "\n";
    wallet.add(2'550);
    std::cout << "Apos +25,50:   " << fmtMoney(wallet.balance()) << "\n";
    if (wallet.subtract(5'000)) std::cout << "Compra R$ 50,00 OK -> " << fmtMoney(wallet.balance()) << "\n";
    if (!wallet.subtract(999'999)) std::cout << "Compra recusada (saldo insuficiente): " << fmtMoney(wallet.balance()) << "\n";
    mem.write<Cents>(balAddr, wallet.balance());           // espelha na arena
    std::cout << std::hex << "Saldo na arena em 0x" << balAddr << std::dec
              << " = " << fmtMoney(mem.read<Cents>(balAddr)) << "\n";
    saveBalance("save_local.txt", wallet.balance());
    Cents loaded = 0;
    if (loadBalance("save_local.txt", loaded)) std::cout << "Carregado de save_local.txt: " << fmtMoney(loaded) << "\n";

    return 0;
}
