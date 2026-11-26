# CyEIP 0.1.0

[English](VERSION.md) · [Français](VERSION.fr.md)

**Status: in development.** This is the source version declared by CMake and the vcpkg manifest. No release date or binary download is assigned here.

## Available functionality

- Application-owned typed capabilities, local worker handlers and configurable provider routes.
- Unary and streaming jobs, progress, cooperative cancellation and application-thread event delivery.
- Peer and host modes with TLS, certificate pinning, tokens, resource transfer and bounded session resumption.
- Direct, reverse, tunnel-compatible and relay deployment; end-to-end encryption for relayed sessions.
- Optional `llm.chat` contract and OpenAI-compatible adapter.
- CMake module selection, install exports, examples, fuzz targets and local verification scripts.

## Changes represented by this source version

- Consistent Boost.Asio/Beast definitions across network consumers and corrected Linux compilation.
- Network shutdown and I/O-thread lifetime fixes.
- Persistent reverse-client certificates, immediate connection-state reporting and a shorter reverse-host retry interval.
- Reporting of sessions that close before authentication and improved demo failure handling.

## Known limitations

- macOS remains unverified despite the supplied preset. Windows and Linux are the project's established build targets.
- The public contracts and implementation are still evolving. Review compatibility before upgrading an application.
- Session replay is bounded by the host grace period and does not persist across a host restart.
- The demo generator is synthetic. Real engines, models, tunnels and service accounts are supplied separately.
- The service adapter covers text chat, not the complete feature set of every compatible API.

No hosted issue tracker or binary release is linked in this checkout. This limitations list is not a statement that the software has no other defects. See the [manual](Documentation/Documentation.html#/en/troubleshooting) for diagnosis and the [MIT license](LICENSE) for terms.
