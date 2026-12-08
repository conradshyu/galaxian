#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <mmsystem.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <random>
#include <string>
#include <vector>

#pragma comment(lib, "winmm.lib")

namespace {
constexpr int WorldWidth = 800;
constexpr int WorldHeight = 600;
constexpr double Pi = 3.14159265358979323846;

struct Shot {
    double x, y, velocity;
    bool player;
};

struct Enemy {
    int row, column;
    bool alive = true;
    bool diving = false;
    double x = 0, y = 0, diveTime = 0;
};

struct Star {
    int x, y, brightness;
};

enum class Sound { Fire, Hit, Damage };

class Game {
public:
    explicit Game(HWND window) : hwnd(window), rng(std::random_device{}()) {
        loadBest();
        sounds[0] = makeSound(750, 300, 0.10);
        sounds[1] = makeSound(400, 100, 0.15);
        sounds[2] = makeSound(180, 55, 0.30);
        for (int i = 0; i < 100; ++i)
            stars.push_back({randomInt(0, 799), randomInt(0, 599), randomInt(100, 240)});
        reset();
    }

    ~Game() {
        PlaySoundW(nullptr, nullptr, 0);
    }

    void reset() {
        score = 0;
        lives = 3;
        wave = 1;
        playerX = 400;
        left = right = fire = false;
        gameOver = false;
        invulnerable = 0;
        newWave();
    }

    void key(WPARAM key, bool pressed) {
        if (key == VK_LEFT) left = pressed;
        if (key == VK_RIGHT) right = pressed;
        if (key == VK_SPACE) fire = pressed;
        if (key == VK_RETURN && pressed && gameOver) reset();
    }

    void releaseKeys() { left = right = fire = false; }

    void update(double dt) {
        if (gameOver) return;
        elapsed += dt;
        invulnerable = std::max(0.0, invulnerable - dt);
        playerX = std::clamp(playerX + (static_cast<int>(right) - static_cast<int>(left)) * 300.0 * dt,
                             24.0, 776.0);
        fireCooldown -= dt;
        if (fire && fireCooldown <= 0) {
            shots.push_back({playerX, 538, -480, true});
            fireCooldown = 0.24;
            play(Sound::Fire);
        }

        diveCooldown -= dt;
        if (diveCooldown <= 0) {
            std::vector<size_t> candidates;
            for (size_t i = 0; i < enemies.size(); ++i)
                if (enemies[i].alive && !enemies[i].diving) candidates.push_back(i);
            if (!candidates.empty()) {
                Enemy& e = enemies[candidates[randomInt(0, static_cast<int>(candidates.size()) - 1)]];
                formationPosition(e, e.x, e.y);
                e.diving = true;
                e.diveTime = 0;
            }
            diveCooldown = std::max(0.55, 2.3 - wave * 0.12);
        }

        enemyFireCooldown -= dt;
        if (enemyFireCooldown <= 0) {
            std::vector<size_t> candidates;
            for (size_t i = 0; i < enemies.size(); ++i)
                if (enemies[i].alive) candidates.push_back(i);
            if (!candidates.empty()) {
                Enemy& e = enemies[candidates[randomInt(0, static_cast<int>(candidates.size()) - 1)]];
                double x, y;
                position(e, x, y);
                shots.push_back({x, y + 15, 200.0 + wave * 8.0, false});
            }
            enemyFireCooldown = std::max(0.4, 1.4 - wave * 0.06);
        }

        for (Enemy& e : enemies) {
            if (!e.alive || !e.diving) continue;
            e.diveTime += dt;
            e.y += (115 + wave * 7) * dt;
            e.x += std::sin(e.diveTime * 4) * 90 * dt;
            if (e.y > 625) e.diving = false;
            if (e.diving && invulnerable <= 0 && std::abs(e.x - playerX) < 22 && std::abs(e.y - 550) < 18) {
                e.alive = false;
                hurt();
            }
        }

        for (Shot& s : shots) {
            s.y += s.velocity * dt;
            if (s.player) {
                for (Enemy& e : enemies) {
                    if (!e.alive) continue;
                    double x, y;
                    position(e, x, y);
                    if (std::abs(s.x - x) < 17 && std::abs(s.y - y) < 15) {
                        e.alive = false;
                        s.y = -100;
                        score += (5 - e.row) * 20 * (e.diving ? 2 : 1);
                        if (score > best) { best = score; saveBest(); }
                        play(Sound::Hit);
                        break;
                    }
                }
            } else if (invulnerable <= 0 && std::abs(s.x - playerX) < 17 && std::abs(s.y - 550) < 15) {
                s.y = 700;
                hurt();
            }
        }
        shots.erase(std::remove_if(shots.begin(), shots.end(),
                                   [](const Shot& s) { return s.y < -20 || s.y > 620; }), shots.end());
        if (!gameOver && std::none_of(enemies.begin(), enemies.end(), [](const Enemy& e) { return e.alive; })) {
            ++wave;
            newWave();
        }
    }

    void draw(HDC dc) const {
        RECT background{0, 0, WorldWidth, WorldHeight};
        FillRect(dc, &background, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
        for (const Star& star : stars)
            SetPixelV(dc, star.x, (star.y + static_cast<int>(elapsed * 25)) % WorldHeight,
                      RGB(star.brightness, star.brightness, star.brightness));

        SetBkMode(dc, TRANSPARENT);
        SetTextColor(dc, RGB(240, 240, 240));
        text(dc, 20, 15, L"SCORE  " + std::to_wstring(score));
        text(dc, 275, 15, L"BEST  " + std::to_wstring(best));
        text(dc, 550, 15, L"LIVES  " + std::to_wstring(lives) + L"    WAVE  " + std::to_wstring(wave));
        if (scoreError) {
            SetTextColor(dc, RGB(255, 160, 80));
            text(dc, 20, 40, L"High score storage unavailable");
        }

        for (const Enemy& e : enemies) {
            if (!e.alive) continue;
            double x, y;
            position(e, x, y);
            const COLORREF colors[] = {RGB(255, 210, 80), RGB(245, 80, 85), RGB(220, 100, 200),
                                       RGB(80, 180, 255), RGB(80, 230, 190)};
            enemySprite(dc, static_cast<int>(x), static_cast<int>(y), colors[e.row]);
        }
        for (const Shot& s : shots) {
            rectangle(dc, static_cast<int>(s.x) - 2, static_cast<int>(s.y) - 7,
                      static_cast<int>(s.x) + 2, static_cast<int>(s.y) + 7,
                      s.player ? RGB(255, 245, 140) : RGB(255, 100, 80));
        }
        if (!gameOver && (invulnerable <= 0 || static_cast<int>(invulnerable * 8) % 2 == 0))
            playerSprite(dc, static_cast<int>(playerX), 550);
        if (gameOver) {
            SetTextColor(dc, RGB(255, 220, 100));
            centered(dc, 375, L"GAME OVER");
            SetTextColor(dc, RGB(240, 240, 240));
            centered(dc, 400, L"Press Enter to play again");
        }
    }

private:
    HWND hwnd;
    std::mt19937 rng;
    std::vector<Enemy> enemies;
    std::vector<Shot> shots;
    std::vector<Star> stars;
    std::vector<BYTE> sounds[3];
    int score = 0, best = 0, lives = 3, wave = 1;
    double playerX = 400, elapsed = 0, invulnerable = 0;
    double fireCooldown = 0, diveCooldown = 0, enemyFireCooldown = 0;
    bool left = false, right = false, fire = false, gameOver = false;
    bool scoreError = false, scoreReadFailed = false;
    std::wstring scorePath;

    int randomInt(int min, int max) { return std::uniform_int_distribution<int>(min, max)(rng); }

    void newWave() {
        enemies.clear();
        shots.clear();
        for (int row = 0; row < 5; ++row)
            for (int col = 0; col < 10; ++col)
                enemies.push_back(Enemy{row, col});
        fireCooldown = 0;
        diveCooldown = 1.5;
        enemyFireCooldown = 1.0;
    }

    void formationPosition(const Enemy& e, double& x, double& y) const {
        x = 175 + e.column * 50 + std::sin(elapsed * 0.8) * 65;
        y = 100 + e.row * 34 + std::sin(elapsed * 1.1 + e.column * 0.3) * 5;
    }
    void position(const Enemy& e, double& x, double& y) const {
        if (e.diving) { x = e.x; y = e.y; }
        else formationPosition(e, x, y);
    }
    void hurt() {
        --lives;
        invulnerable = 1.5;
        play(Sound::Damage);
        if (lives <= 0) gameOver = true;
    }
    void play(Sound sound) {
        PlaySoundA(reinterpret_cast<LPCSTR>(sounds[static_cast<int>(sound)].data()),
                   nullptr, SND_ASYNC | SND_MEMORY | SND_NODEFAULT);
    }
    static std::vector<BYTE> makeSound(double start, double end, double duration) {
        constexpr int sampleRate = 22050;
        int samples = static_cast<int>(sampleRate * duration);
        std::vector<BYTE> wav(44 + samples);
        auto u16 = [&wav](int at, unsigned n) { wav[at] = static_cast<BYTE>(n); wav[at + 1] = static_cast<BYTE>(n >> 8); };
        auto u32 = [&wav](int at, unsigned n) {
            for (int i = 0; i < 4; ++i) wav[at + i] = static_cast<BYTE>(n >> (8 * i));
        };
        const char riff[] = "RIFF", wave[] = "WAVEfmt ", data[] = "data";
        std::copy(riff, riff + 4, wav.begin());
        u32(4, 36 + samples);
        std::copy(wave, wave + 8, wav.begin() + 8);
        u32(16, 16); u16(20, 1); u16(22, 1); u32(24, sampleRate);
        u32(28, sampleRate); u16(32, 1); u16(34, 8);
        std::copy(data, data + 4, wav.begin() + 36);
        u32(40, samples);
        double phase = 0;
        for (int i = 0; i < samples; ++i) {
            double t = static_cast<double>(i) / samples;
            phase += 2 * Pi * (start + (end - start) * t) / sampleRate;
            wav[44 + i] = static_cast<BYTE>(128 + std::sin(phase) * 70 * (1 - t));
        }
        return wav;
    }

    void loadBest() {
        DWORD length = GetEnvironmentVariableW(L"LOCALAPPDATA", nullptr, 0);
        if (!length) { scoreError = scoreReadFailed = true; return; }
        std::wstring path(length, L'\0');
        DWORD copied = GetEnvironmentVariableW(L"LOCALAPPDATA", &path[0], length);
        if (!copied || copied >= length) { scoreError = scoreReadFailed = true; return; }
        path.resize(copied);
        path += L"\\GalaxianWin32";
        if (!CreateDirectoryW(path.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
            scoreError = scoreReadFailed = true;
            return;
        }
        scorePath = path + L"\\highscore.txt";
        HANDLE file = CreateFileW(scorePath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) {
            if (GetLastError() != ERROR_FILE_NOT_FOUND) scoreError = scoreReadFailed = true;
            return;
        }
        char buffer[32]{};
        DWORD read = 0;
        bool ok = ReadFile(file, buffer, sizeof(buffer) - 1, &read, nullptr) != FALSE;
        LARGE_INTEGER size{};
        ok = ok && GetFileSizeEx(file, &size) && size.QuadPart == read;
        CloseHandle(file);
        char* end = nullptr;
        long value = std::strtol(buffer, &end, 10);
        while (*end == '\r' || *end == '\n' || *end == ' ') ++end;
        if (!ok || end == buffer || *end || value < 0 || value > 1000000000L) {
            scoreError = scoreReadFailed = true;
            return;
        }
        best = static_cast<int>(value);
    }

    void saveBest() {
        if (scoreReadFailed) return;
        std::wstring temp = scorePath + L".tmp";
        HANDLE file = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                  FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file == INVALID_HANDLE_VALUE) { scoreError = true; return; }
        char buffer[32];
        int length = std::snprintf(buffer, sizeof(buffer), "%d\n", best);
        DWORD written = 0;
        bool ok = WriteFile(file, buffer, static_cast<DWORD>(length), &written, nullptr) &&
                  written == static_cast<DWORD>(length);
        if (!CloseHandle(file)) ok = false;
        if (ok) ok = MoveFileExW(temp.c_str(), scorePath.c_str(),
                                 MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != FALSE;
        if (!ok) DeleteFileW(temp.c_str());
        scoreError = !ok;
    }

    static void rectangle(HDC dc, int x1, int y1, int x2, int y2, COLORREF color) {
        HBRUSH brush = CreateSolidBrush(color);
        if (!brush) return;
        RECT rect{x1, y1, x2, y2};
        FillRect(dc, &rect, brush);
        DeleteObject(brush);
    }
    static void enemySprite(HDC dc, int x, int y, COLORREF color) {
        rectangle(dc, x - 6, y - 10, x + 6, y + 9, color);
        rectangle(dc, x - 15, y - 5, x + 15, y + 5, color);
        rectangle(dc, x - 13, y + 5, x - 8, y + 10, color);
        rectangle(dc, x + 8, y + 5, x + 13, y + 10, color);
        rectangle(dc, x - 5, y - 4, x - 2, y - 1, RGB(0, 0, 0));
        rectangle(dc, x + 2, y - 4, x + 5, y - 1, RGB(0, 0, 0));
    }
    static void playerSprite(HDC dc, int x, int y) {
        rectangle(dc, x - 15, y - 3, x + 15, y + 10, RGB(80, 210, 255));
        rectangle(dc, x - 8, y - 9, x + 8, y + 5, RGB(180, 240, 255));
        rectangle(dc, x - 3, y - 15, x + 3, y - 4, RGB(255, 255, 255));
    }
    static void text(HDC dc, int x, int y, const std::wstring& value) {
        TextOutW(dc, x, y, value.c_str(), static_cast<int>(value.size()));
    }
    static void centered(HDC dc, int y, const std::wstring& value) {
        RECT rect{0, y, WorldWidth, y + 24};
        DrawTextW(dc, value.c_str(), static_cast<int>(value.size()), &rect, DT_CENTER | DT_SINGLELINE);
    }
};

Game* game = nullptr;
std::chrono::steady_clock::time_point lastTick;

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_CREATE:
        game = new Game(hwnd);
        lastTick = std::chrono::steady_clock::now();
        if (!SetTimer(hwnd, 1, 16, nullptr)) {
            MessageBoxW(hwnd, L"Could not start the game timer.", L"Galaxian", MB_OK | MB_ICONERROR);
            delete game;
            game = nullptr;
            return -1;
        }
        return 0;
    case WM_TIMER:
        if (game && wParam == 1) {
            auto now = std::chrono::steady_clock::now();
            double dt = std::chrono::duration<double>(now - lastTick).count();
            lastTick = now;
            game->update(std::min(dt, 0.05));
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    case WM_KEYDOWN:
        if (game) game->key(wParam, true);
        return 0;
    case WM_KEYUP:
        if (game) game->key(wParam, false);
        return 0;
    case WM_KILLFOCUS:
        if (game) game->releaseKeys();
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC screen = BeginPaint(hwnd, &ps);
        RECT client;
        GetClientRect(hwnd, &client);
        int width = client.right, height = client.bottom;
        if (game && width > 0 && height > 0) {
            HDC buffer = CreateCompatibleDC(screen);
            HBITMAP bitmap = buffer ? CreateCompatibleBitmap(screen, width, height) : nullptr;
            if (buffer && bitmap) {
                HGDIOBJ old = SelectObject(buffer, bitmap);
                SetMapMode(buffer, MM_ANISOTROPIC);
                SetWindowExtEx(buffer, WorldWidth, WorldHeight, nullptr);
                SetViewportExtEx(buffer, width, height, nullptr);
                game->draw(buffer);
                SetMapMode(buffer, MM_TEXT);
                BitBlt(screen, 0, 0, width, height, buffer, 0, 0, SRCCOPY);
                SelectObject(buffer, old);
            } else {
                FillRect(screen, &client, static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
                SetBkMode(screen, TRANSPARENT);
                SetTextColor(screen, RGB(255, 255, 255));
                DrawTextW(screen, L"Unable to allocate the drawing buffer.", -1, &client, DT_CENTER | DT_VCENTER | DT_SINGLELINE);
            }
            if (bitmap) DeleteObject(bitmap);
            if (buffer) DeleteDC(buffer);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        KillTimer(hwnd, 1);
        delete game;
        game = nullptr;
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, message, wParam, lParam);
}
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE, PWSTR, int show) {
    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WindowProc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.lpszClassName = L"GalaxianWin32Window";
    if (!RegisterClassExW(&wc)) {
        MessageBoxW(nullptr, L"Could not register the window class.", L"Galaxian", MB_OK | MB_ICONERROR);
        return 1;
    }
    RECT rect{0, 0, WorldWidth, WorldHeight};
    AdjustWindowRect(&rect, WS_OVERLAPPEDWINDOW, FALSE);
    HWND hwnd = CreateWindowExW(0, wc.lpszClassName, L"Galaxian - Win32",
                                WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                rect.right - rect.left, rect.bottom - rect.top,
                                nullptr, nullptr, instance, nullptr);
    if (!hwnd) {
        MessageBoxW(nullptr, L"Could not create the game window.", L"Galaxian", MB_OK | MB_ICONERROR);
        return 1;
    }
    ShowWindow(hwnd, show);
    UpdateWindow(hwnd);
    MSG msg;
    int result;
    while ((result = GetMessageW(&msg, nullptr, 0, 0)) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return result == -1 ? 1 : static_cast<int>(msg.wParam);
}
