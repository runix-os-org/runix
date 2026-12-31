# C++ и Rust для Runix (4.7)

    ./make_cxx.sh lib                    один раз: библиотека C++ (LLVM 14: libc++, libc++abi, libunwind)
    ./make_cxx.sh ИМЯ файл.cpp ...       программа на C++17: build/ports/ИМЯ.bin (32) и build/ports64/ИМЯ.bin (64)
    ./make_cxx.sh ИМЯ папка              программа на Rust (папка с Cargo.toml), только 64 бита

- C++: исключения, STL, потоки, iostream, файлы, chrono. Нет: std::filesystem, wchar_t-потоков.
- Rust: без `std`; библиотека `prog/rust/runix` (println!, input, fs, frame, key, mouse, note, fetch) и `alloc`. Пример: `prog/rust/test`.
- Память программы с кучей — 11,5 МБ. Стек 512 КБ; больше — `extern "C" { unsigned __rx_stack_size = 3 << 20; }`.
- Проверки: `prog/cxx/test/cxxtest.cpp`, `prog/rust/test`. Порт со своей сборкой: `ports/ИМЯ/build.sh`.
