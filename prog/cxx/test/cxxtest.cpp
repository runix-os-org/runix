// Проверка C++ в Runix: cxxtest
#include <ctime>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <fstream>
#include <functional>
#include <iomanip>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <regex>
#include <sstream>
#include <stdexcept>
#include <string>
#include <thread>
#include <unordered_map>
#include <variant>
#include <vector>
static int ok, bad;
#define T(name, e) do { if (e) ok++; else { bad++; std::cout << "BAD " << name << "\n"; } } while (0)
struct Base { virtual ~Base() {} virtual int f() { return 1; } };
struct Der : Base { int f() override { return 2; } };
static int gone; struct Guard { ~Guard() { gone++; } };
static int global_ctor = [] { return 41 + 1; }();
static int deep(int n) { Guard g; if (!n) throw std::runtime_error("дно"); return deep(n - 1) + 1; }
thread_local int tl = 5;
int main(int argc, char** argv) {
    T("ctor", global_ctor == 42);
    std::map<std::string, int> m{{"b", 2}, {"a", 1}}; std::string s; for (auto& [k, v] : m) s += k + std::to_string(v); T("map", s == "a1b2");
    try { deep(50); T("throw", false); } catch (const std::exception& e) { T("catch", std::string(e.what()) == "дно"); } T("unwind", gone == 51);
    try { try { throw 7; } catch (int) { throw; } } catch (int x) { T("rethrow", x == 7); }
    try { std::vector<int>().at(3); T("at", false); } catch (const std::out_of_range&) { T("at", true); }
    try { volatile size_t big = 2000000000; std::string x(big, 'a'); T("bad_alloc", x[big - 1] == 'b'); } catch (const std::bad_alloc&) { T("bad_alloc", true); } catch (const std::length_error&) { T("bad_alloc", true); }
    std::unique_ptr<Base> b = std::make_unique<Der>(); T("rtti", dynamic_cast<Der*>(b.get()) && b->f() == 2);
    std::ostringstream o; o << std::fixed << std::setprecision(3) << 3.14159 << ' ' << std::hex << 255 << ' ' << 1.5L; T("stream " + o.str(), o.str() == "3.142 ff 1.500");
    std::istringstream in("12 3.5 слово"); int i; double d; std::string w; in >> i >> d >> w; T("istream", i == 12 && d == 3.5 && w == "слово");
    std::vector<int> v(1000); std::mt19937 g(5); for (int& x : v) x = g() % 1000; std::sort(v.begin(), v.end()); T("sort", std::is_sorted(v.begin(), v.end()));
    T("mt19937", std::mt19937(5489u)() == 3499211612u); std::random_device rd; T("random", rd() != rd());
    std::unordered_map<std::string, std::function<int(int)>> u; u["x2"] = [](int x) { return x * 2; }; T("lambda", u["x2"](21) == 42);
    std::variant<int, std::string> var = "строка"; T("variant", std::get<std::string>(var).size() == 12);
    std::smatch sm; std::string date = "30.12.2026"; T("regex", std::regex_match(date, sm, std::regex("(\\d+)\\.(\\d+)\\.(\\d+)")) && sm[3] == "2026");
    std::atomic<long long> sum{0}; std::mutex mx; int n = 0;
    { std::thread a([&] { tl = 9; for (int k = 0; k < 1000; k++) { sum += k; std::lock_guard<std::mutex> l(mx); n++; } }); for (int k = 0; k < 1000; k++) { sum += k; std::lock_guard<std::mutex> l(mx); n++; } a.join(); }
    T("thread", sum == 999000 && n == 2000); T("thread_local", tl == 5);
    { std::ofstream f("/cxxtest.txt"); f << "раз\nдва\n"; } { std::ifstream f("/cxxtest.txt"); std::string a, c; std::getline(f, a); std::getline(f, c); T("file", a == "раз" && c == "два"); } remove("/cxxtest.txt");
    auto t = std::chrono::steady_clock::now(); std::this_thread::sleep_for(std::chrono::milliseconds(50)); auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t).count(); T("chrono", ms >= 30 && ms < 1000);
    T("math", std::abs(std::hypot(3.0, 4.0) - 5) < 1e-12 && std::abs(std::tgamma(5.0) - 24) < 1e-9 && std::abs(std::erf(1.0) - 0.8427007929497149) < 1e-12 && std::abs(std::cbrt(27.0) - 3) < 1e-12);
    { bool g = true; for (int i = 1; i < 300; i += 7) { void* p = malloc(i); g &= ((size_t)p & 15) == 0; void* q = realloc(p, i * 3); g &= ((size_t)q & 15) == 0; free(q); void* r = aligned_alloc(64, 64 * i); g &= ((size_t)r & 63) == 0; free(r); } T("malloc16", g); }
    { struct tm z{}; z.tm_year = 124; z.tm_mon = 1; z.tm_mday = 29; z.tm_hour = 13; z.tm_min = 5; time_t v = mktime(&z); char b[64]; strftime(b, 64, "%d.%m.%Y %H:%M %a %B %j", &z); T("time", v == 1709211900 && !strcmp(b, "29.02.2024 13:05 Thu February 060")); }
    std::cout << "C++ " << sizeof(void*) * 8 << ": ok " << ok << ", bad " << bad << std::endl;
    return bad != 0;
}
