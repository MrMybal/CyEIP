#include "Check.h"

#include <cyeip/CyEIP.h>

CYEIP_TEST(cli_client_remote) {
    auto o = cyeip::cli::parse(std::vector<std::string>{"generate", "--remote", "wss://pc:7777", "--token", "t",
                                                        "--fingerprint", "sha256:AA", "prompt"});
    CYEIP_CHECK(o.ok());
    if (!o.ok())
        return;
    CYEIP_CHECK(!o->serve && o->hasPeer);
    CYEIP_CHECK(o->peer.url == "wss://pc:7777" && o->peer.token == "t" && o->peer.fingerprint == "sha256:AA");
    CYEIP_CHECK(o->args == std::vector<std::string>({"generate", "prompt"}));
}

CYEIP_TEST(cli_host_options) {
    auto o = cyeip::cli::parse(std::vector<std::string>{"--serve", "--listen", "0.0.0.0:9000", "--relay", "wss://r",
                                                        "--relay-key", "k", "--expose", "a.b,c.d", "--machine",
                                                        "gpu=Tesla T4", "--token", "t"});
    CYEIP_CHECK(o.ok());
    if (!o.ok())
        return;
    CYEIP_CHECK(o->serve && !o->hasPeer);
    CYEIP_CHECK(o->host.listen == "0.0.0.0:9000" && o->host.relay == "wss://r" && o->host.relayKey == "k");
    CYEIP_CHECK(o->host.expose.size() == 2 && o->host.expose[1] == "c.d");
    CYEIP_CHECK(o->host.machineExtra.at("gpu") == "Tesla T4");
    CYEIP_CHECK(o->host.token == "t");
}

CYEIP_TEST(cli_errors) {
    CYEIP_CHECK(!cyeip::cli::parse(std::vector<std::string>{"--remote"}).ok());
    CYEIP_CHECK(!cyeip::cli::parse(std::vector<std::string>{"--relay", "wss://r"}).ok()); // client needs --room
    CYEIP_CHECK(!cyeip::cli::parse(std::vector<std::string>{"--remote", "wss://a", "--wait-host", ":1"}).ok());
    CYEIP_CHECK(!cyeip::cli::parse(std::vector<std::string>{"--serve", "--remote", "wss://a"}).ok());
    CYEIP_CHECK(!cyeip::cli::parse(std::vector<std::string>{"--machine", "novalue"}).ok());
    CYEIP_CHECK(!cyeip::cli::usage().empty());
}

CYEIP_TEST(cli_apply_routes_to_peer_then_local) {
    cyeip::RuntimeOptions ro;
    ro.log = [](cyeip::LogLevel, std::string_view) {};
    cyeip::Runtime rt(ro);
    auto o = cyeip::cli::parse(std::vector<std::string>{"--remote", "ws://127.0.0.1:1", "--peer-name", "gpu"});
    CYEIP_CHECK(o.ok());
    if (!o.ok())
        return;
    o->peer.autoConnect = false;
    CYEIP_CHECK(cyeip::cli::apply(rt, *o).ok());
    CYEIP_CHECK(rt.provider("peer:gpu") != nullptr);
    auto route = rt.route("anything");
    CYEIP_CHECK(route.provider == "peer:gpu" && route.fallback == std::vector<std::string>({"local"}));
}
