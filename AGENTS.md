# Agents

This repository is **CyEIP**, a C++20 library (MIT) that routes an application's
capabilities to a local engine, a remote peer running the same application, or
an external service. The design is in `docs/DESIGN.md`.

- **No hosted CI.** Never add `.github/workflows/` or rely on GitHub Actions.
  Verify every change locally with `tools/check.ps1` (Windows) or
  `tools/check.sh` (Linux, macOS).
- **The core stays generic.** Never hard-code an application's capability in
  `Core`; standard capabilities live only in the optional `Std` module.
- **Cross-platform.** Windows, Linux and macOS; Clang is the reference compiler,
  MSVC and GCC must keep building. Avoid `std::format` and `std::jthread` in the
  public API (Apple Clang).
- **Modules.** Add a module with `cyeip_add_module` in `CMakeLists.txt`, declare
  its dependencies in `CYEIP_DEPS_<Module>`, add it to `CYEIP_ALL_MODULES`, to
  the isolation list in both check scripts and to `include/cyeip/CyEIP.h`.
- **Dependencies.** vcpkg manifest (`vcpkg.json`, baseline pinned to the commit
  embedded in the Visual Studio 2022 vcpkg). Boost and OpenSSL never appear in
  public headers; reflect-cpp does (capability types are reflected). Every
  target that includes Boost uses `CYEIP_BOOST_DEFINITIONS`: mixed Asio/Beast
  definitions are an ODR violation that crashes on Linux.
- **Threads.** Network handlers run on `net::IoThread`; application callbacks run
  only from `Runtime::poll()` or the dispatcher. Never block the network thread.
- **Style.** `.clang-format` (LLVM base, 4 spaces, 110 columns); code, identifiers
  and commit messages in English; user documentation in English with a `.fr.md`
  translation.
