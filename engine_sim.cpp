// engine_sim.cpp - Laboratorio didatico AUTOCONTIDO (nenhum processo externo e tocado).
// Compilar: g++ -std=c++17 -O2 engine_sim.cpp -o engine_sim
#include <array>
#include <cctype>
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
// Interface interativa de terminal
// =============================================================================
static bool readLine(std::string& s) { return static_cast<bool>(std::getline(std::cin, s)); }

// Le um numero (aceita virgula ou ponto). Enter vazio = mantem valor atual.
static bool askFloat(const std::string& prompt, float& value) {
    std::cout << prompt << " [atual " << value << "]: ";
    std::string s;
    if (!readLine(s)) return false;
    for (char& c : s) if (c == ',') c = '.';
    if (s.empty()) return true;
    try { value = std::stof(s); } catch (...) { std::cout << "  Valor invalido, mantido.\n"; }
    return true;
}

// Converte "12,50" / "12.5" / "12" em centavos SEM usar float. Retorna false se invalido.
static bool parseCents(std::string s, Cents& out) {
    for (char& c : s) if (c == ',') c = '.';
    if (s.empty()) return false;
    std::size_t dot = s.find('.');
    std::string whole = s.substr(0, dot);
    std::string frac  = dot == std::string::npos ? "" : s.substr(dot + 1);
    if (whole.empty() || whole.size() > 12 || frac.size() > 2) return false;
    for (char c : whole) if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    for (char c : frac)  if (!std::isdigit(static_cast<unsigned char>(c))) return false;
    while (frac.size() < 2) frac += '0';
    out = std::stoll(whole) * 100 + std::stoll(frac);
    return true;
}

struct Sim {
    SimulatedMemory mem;
    GameClock clock;
    Vec3 camPos{0.0f, 1.7f, 0.0f};
    float yaw = 0.0f, pitch = 0.0f, fov = 70.0f;
    Wallet wallet{10'000};
    static constexpr const char* kSave = "save_local.txt";

    Sim() {
        writePosition(mem, kEntityBase, {0.0f, 0.0f, -10.0f});
        mem.write<float>(kEntityBase + kOffMoveSpeed, 5.0f);
        mem.write<Cents>(kEntityBase + kOffBalance, wallet.balance());
    }
    void syncWallet() { mem.write<Cents>(kEntityBase + kOffBalance, wallet.balance()); }
};

static void cameraMenu(Sim& s) {
    std::cout << "\n--- CAMERA ---\n";
    if (!askFloat("Yaw   (graus, 0 = olhando -Z)", s.yaw)) return;
    if (!askFloat("Pitch (graus, -89..89)", s.pitch)) return;
    s.pitch = std::fmax(-89.0f, std::fmin(89.0f, s.pitch));
    if (!askFloat("FOV vertical (graus, 20..120)", s.fov)) return;
    s.fov = std::fmax(20.0f, std::fmin(120.0f, s.fov));

    const int W = 1280, H = 720;
    Vec3 fwd = forwardFromYawPitch(s.yaw, s.pitch);
    Mat4 view = lookAt(s.camPos, fwd);
    Mat4 vp = multiply(perspective(s.fov, float(W) / H, 0.1f, 1000.0f), view);
    Vec3 target = readPosition(s.mem, kEntityBase);

    std::cout << "Camera em (" << s.camPos.x << ", " << s.camPos.y << ", " << s.camPos.z << ")\n"
              << "Direcao: (" << fwd.x << ", " << fwd.y << ", " << fwd.z << ")\n"
              << "ViewMatrix:\n";
    for (int i = 0; i < 4; ++i)
        std::cout << "  [" << std::setw(8) << view.m[i][0] << ' ' << std::setw(8) << view.m[i][1] << ' '
                  << std::setw(8) << view.m[i][2] << ' ' << std::setw(8) << view.m[i][3] << "]\n";
    float sx, sy;
    std::cout << "Entidade em (" << target.x << ", " << target.y << ", " << target.z << ") -> ";
    if (worldToScreen(vp, target, W, H, sx, sy)) {
        bool inside = sx >= 0 && sx <= W && sy >= 0 && sy <= H;
        std::cout << "tela (" << sx << ", " << sy << ")" << (inside ? "" : "  [fora da tela]") << "\n";
    } else {
        std::cout << "atras da camera (nao desenhada)\n";
    }
}

static void timeMenu(Sim& s) {
    std::cout << "\n--- TIMESCALE / VELOCIDADE ---\n";
    if (!askFloat("TimeScale (0 = pausa, 0.5 = lento, 2 = rapido)", s.clock.timeScale)) return;
    s.clock.timeScale = std::fmax(0.0f, std::fmin(10.0f, s.clock.timeScale));
    float speed = s.mem.read<float>(kEntityBase + kOffMoveSpeed);
    if (!askFloat("Velocidade da entidade (u/s)", speed)) return;
    speed = std::fmax(0.0f, std::fmin(1000.0f, speed));
    s.mem.write<float>(kEntityBase + kOffMoveSpeed, speed);

    // Simula 1 segundo REAL a 60 FPS movendo a entidade em +X (dt fixo * timeScale).
    const float realDt = 1.0f / 60.0f;
    Vec3 pos = readPosition(s.mem, kEntityBase);
    float startX = pos.x;
    for (int f = 0; f < 60; ++f) pos.x += speed * s.clock.scaledDt(realDt);
    writePosition(s.mem, kEntityBase, pos);
    std::cout << "Simulado 1s real a 60 FPS: X " << startX << " -> " << pos.x
              << "  (deslocou " << pos.x - startX << " u)\n";
}

static void transformMenu(Sim& s) {
    std::cout << "\n--- TRANSFORM (leitura/escrita por endereco + offset) ---\n";
    std::cout << std::hex << "Base da entidade: 0x" << kEntityBase << " | X +0x" << kOffPosX
              << " Y +0x" << kOffPosY << " Z +0x" << kOffPosZ << std::dec << "\n";
    Vec3 p = readPosition(s.mem, kEntityBase);
    std::cout << "Posicao lida: (" << p.x << ", " << p.y << ", " << p.z << ")\n";
    if (!askFloat("Novo X", p.x)) return;
    if (!askFloat("Novo Y", p.y)) return;
    if (!askFloat("Novo Z", p.z)) return;
    writePosition(s.mem, kEntityBase, p);
    p = readPosition(s.mem, kEntityBase);
    std::cout << "Posicao gravada e relida: (" << p.x << ", " << p.y << ", " << p.z << ")\n";
}

static void walletMenu(Sim& s) {
    for (;;) {
        std::cout << "\n--- ECONOMIA --- Saldo: " << fmtMoney(s.wallet.balance()) << "\n"
                  << " 1) Adicionar   2) Subtrair   3) Salvar em arquivo   4) Carregar do arquivo   0) Voltar\n> ";
        std::string op;
        if (!readLine(op) || op == "0") return;
        if (op == "1" || op == "2") {
            std::cout << "Valor em reais (ex.: 12,50): ";
            std::string v; Cents c = 0;
            if (!readLine(v)) return;
            if (!parseCents(v, c)) { std::cout << "Valor invalido.\n"; continue; }
            bool ok = (op == "1") ? s.wallet.add(c) : s.wallet.subtract(c);
            std::cout << (ok ? "OK. " : (op == "1" ? "Recusado (valor invalido ou overflow). "
                                                   : "Recusado: saldo insuficiente ou valor invalido. "));
            s.syncWallet();
            std::cout << "Saldo: " << fmtMoney(s.wallet.balance()) << "\n";
            std::cout << std::hex << "(espelhado na arena em 0x" << kEntityBase + kOffBalance << std::dec << ")\n";
        } else if (op == "3") {
            std::cout << (saveBalance(Sim::kSave, s.wallet.balance()) ? "Salvo em " : "Falha ao salvar em ") << Sim::kSave << "\n";
        } else if (op == "4") {
            Cents c = 0;
            if (loadBalance(Sim::kSave, c)) { s.wallet = Wallet(c); s.syncWallet(); std::cout << "Carregado: " << fmtMoney(c) << "\n"; }
            else std::cout << "Nenhum arquivo valido encontrado (salve primeiro).\n";
        }
    }
}

int main() {
    std::cout << std::fixed << std::setprecision(3);
    Sim sim;
    std::cout << "=== Laboratorio de Engine (simulacao local e autocontida) ===\n";
    for (;;) {
        std::cout << "\n===== MENU =====\n"
                  << " 1) Camera / ViewMatrix\n"
                  << " 2) TimeScale / velocidade\n"
                  << " 3) Transform XYZ\n"
                  << " 4) Economia virtual\n"
                  << " 0) Sair\n> ";
        std::string op;
        if (!readLine(op) || op == "0") break;
        if      (op == "1") cameraMenu(sim);
        else if (op == "2") timeMenu(sim);
        else if (op == "3") transformMenu(sim);
        else if (op == "4") walletMenu(sim);
        else std::cout << "Opcao invalida.\n";
    }
    std::cout << "\nEncerrado. Pressione Enter para fechar...";
    std::string dummy; std::getline(std::cin, dummy);
    return 0;
}
