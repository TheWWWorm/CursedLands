// The Multiplayer screen's and the co-op session's rules.
#include "../EIFormats_coop_world_lease.h"
#include "../EIFormats_netmenu.h"
#include "../EIFormats_upnp.h"
#include "ei_test.h"
using namespace ei::netmenu;

EI_TEST_CASE(netmenuAddress, "netmenu address forms as Session.parse_address") {
    auto a = parseAddress("192.168.1.20");
    CHECK(a.valid && a.host == "192.168.1.20" && a.port == GamePort);
    a = parseAddress(" 203.0.113.7:27015 ");
    CHECK(a.valid && a.host == "203.0.113.7" && a.port == 27015);
    a = parseAddress("[2001:db8::1]:4000");
    CHECK(a.valid && a.host == "2001:db8::1" && a.port == 4000);
    a = parseAddress("[2001:db8::1]");
    CHECK(a.valid && a.port == GamePort);
    CHECK(!parseAddress("").valid);
    CHECK(!parseAddress("ws://example.org").valid);
    CHECK(!parseAddress("host:70000").valid);
    CHECK(!parseAddress("host?listen").valid);
    CHECK(!parseAddress("[::1]x").valid);
}
EI_TEST_CASE(netmenuListTop, "netmenu lists scroll no further than their last full page (PAR-8c65a74)") {
	using ei::netmenu::listTop;
	// Seven entries, five rows: ten notches down stop at 2 (before: 10), and the first notch up moves at once.
	int top = 0;
	for (int i = 0; i < 10; ++i) top = listTop(top, 1, 7, 5);
	CHECK(top == 2);
	CHECK(listTop(top, -1, 7, 5) == 1);
	CHECK(listTop(0, -1, 7, 5) == 0);
	CHECK(listTop(0, 1, 4, 5) == 0);  // a list that fits does not scroll
	CHECK(listTop(9, -1, 7, 7) == 0);  // a stale top past a shrunk list comes back in one notch
}

EI_TEST_CASE(upnpRefusalReason, "upnp names a router's refusal from its SOAP fault, as upnp_port.gd _why (PAR-ae97eb8)") {
	using namespace ei::upnp;
	const std::string fault = "<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>718</errorCode>"
		"<errorDescription>ConflictInMappingEntry</errorDescription></UPnPError></detail></s:Fault></s:Body></s:Envelope>";
	CHECK(soapErrorCode(fault) == 718);
	CHECK(std::string(refusalKey(718)) == "the port is mapped to another computer");
	CHECK(std::string(refusalKey(606)) == "not authorised");
	CHECK(refusalKey(402) == nullptr);  // shown as "error %d"
	CHECK(soapErrorCode("<html>Internal error</html>") == 0);
	CHECK(soapErrorCode("<errorCode>7x</errorCode>") == 0);
}

EI_TEST_CASE(netmenuNames, "netmenu names lose control characters and stop at 24") {
    CHECK(cleanName("  Guest\x01 ") == "Guest");
    CHECK(cleanName("") == "");
    CHECK(decode(cleanName(std::string(40, 'x'))).size() == 24);
    // 26 two-byte characters: the limit counts characters, not bytes.
    std::string cyrillic;
    for (int i = 0; i < 26; ++i) cyrillic += "\xd0\x96";
    CHECK(decode(cleanName(cyrillic)).size() == 24);
    CHECK(cleanChat("hi\nthere") == "hithere");
}
EI_TEST_CASE(netmenuBook, "netmenu address book keeps the last used first and twelve") {
    std::vector<std::string> book;
    for (int i = 0; i < 14; ++i) remember(book, "a" + std::to_string(i));
    CHECK(book.size() == 12 && book[0] == "a13");
    remember(book, " a5 ");
    CHECK(book.size() == 12 && book[0] == "a5");
    remember(book, "");
    CHECK(book[0] == "a5");
}
EI_TEST_CASE(netmenuTargets, "netmenu broadcasts as LanDiscovery.targets") {
    const auto t = lanTargets({"10.1.2.3", "172.16.4.5", "192.168.1.20", "127.0.0.1", "169.254.1.1", "fe80::1"}, {"8.8.8.8", "10.255.255.255"});
    const std::vector<std::string> want{"255.255.255.255", "127.0.0.1", "10.255.255.255", "172.16.255.255", "192.168.1.255", "8.8.8.8"};
    CHECK(t == want);
}
EI_TEST_CASE(netmenuLanWire, "netmenu LAN query and answer round trip with bounds") {
    int64_t t = 0;
    int n = 0;
    CHECK(decodeQuery(encodeQuery(123456, 77), t, n) && t == 123456 && n == 77);
    CHECK(!decodeQuery(bytes("EIq1|1|2"), t, n));
    CHECK(!decodeQuery(bytes("EIq4|x|2"), t, n));
    Game g;
    g.name = "Hostess";
    g.players = 2;
    g.max = 6;
    g.pw = true;
    g.port = 27115;
    g.inGame = true;
    std::map<int, int64_t> sent{{77, 1000}};
    const auto answer = encodeAnswer(g, 1000, 77, "abcd");
    auto heard = decodeAnswer(answer, "192.168.1.20", 1050, sent);
    CHECK(heard.has_value());
    CHECK(heard->name == "Hostess" && heard->players == 2 && heard->max == 6 && heard->pw && heard->inGame && heard->ping == 50);
    CHECK(heard->address == "192.168.1.20:27115" && heard->protocol == Protocol && heard->id == "abcd" && !heard->local);
    // Not a query of ours, another tag, a port out of range.
    CHECK(!decodeAnswer(encodeAnswer(g, 1000, 78, "abcd"), "1.1.1.1", 1050, sent).has_value());
    CHECK(!decodeAnswer(bytes("EIa1 junk data"), "1.1.1.1", 1050, sent).has_value());
    g.port = 70000;
    CHECK(!decodeAnswer(encodeAnswer(g, 1000, 77, "x"), "1.1.1.1", 1050, sent).has_value());
}
EI_TEST_CASE(netmenuLanList, "netmenu LAN list keeps one line a host and forgets silence") {
    LanList list;
    Game a;
    a.id = "A";
    a.ip = "127.0.0.1";
    a.address = "127.0.0.1:1";
    a.name = "b";
    a.ping = 5;
    a.port = 1;
    list.hear(a, 0);
    Game same = a;
    same.ip = "192.168.0.2";
    same.address = "192.168.0.2:1";
    list.hear(same, 100);
    CHECK(list.size() == 1 && list.list()[0].ip == "127.0.0.1");
    Game b;
    b.id = "B";
    b.ip = "10.0.0.1";
    b.address = "10.0.0.1:1";
    b.name = "a";
    b.ping = 1;
    b.players = 3;
    b.port = 1;
    list.hear(b, 200);
    CHECK(list.list()[0].name == "a");
    CHECK(list.list(0, true)[0].name == "b");
    CHECK(list.list(1, true)[0].players == 3);
    CHECK(list.list(3)[0].ping == 1);
    CHECK(list.at("10.0.0.1", 1) != nullptr);
    list.forget(100 + LanForgetMs + 1);
    CHECK(list.size() == 1 && list.list()[0].id == "B");
}
EI_TEST_CASE(netmenuDirectory, "netmenu directory URL and records as InternetDirectory") {
    CHECK(cleanUrl(" https://example.org/dir/ ") == "https://example.org/dir");
    CHECK(cleanUrl("ftp://example.org").empty());
    CHECK(cleanUrl("https://").empty());
    CHECK(cleanUrl("https://user@example.org").empty());
    CHECK(cleanUrl("https://example.org?x=1").empty());
    DirectoryRecord r;
    r.address = "203.0.113.7:27015";
    r.name = "Game";
    r.mode = "coop";
    r.players = 2;
    r.max = 200;
    r.protocol = Protocol;
    auto g = directoryGame(r);
    CHECK(g && g->max == 99 && canJoin(*g));
    r.protocol = 1045;  // No cast stage in its packed motion row.
    g = directoryGame(r);
    CHECK(g && !canJoin(*g));
    r.protocol = 23;  // Godot's: listed but refused with "another protocol".
    g = directoryGame(r);
    CHECK(g && !canJoin(*g));
    r.address = "http://evil";
    CHECK(!directoryGame(r));
    r.address = "a@b";
    CHECK(!directoryGame(r));
    r.address = "ok";
    r.players = 1e9;
    CHECK(!directoryGame(r));
    CHECK(hexId(std::string(32, 'a'), 32));
    CHECK(!hexId(std::string(32, 'G'), 32));
}
// Port audit AUD-cde3260: replies delivered in reverse order, and a publication completing after publishing stopped.
EI_TEST_CASE(netmenuDirectoryReplies, "netmenu directory replies to replaced requests are stale") {
    RequestSlot browse;
    const uint64_t first = browse.begin(), second = browse.begin();
    CHECK(browse.current(second) && !browse.current(first));  // the first refresh's late rows are dropped
    RequestSlot publish;
    const uint64_t post = publish.begin();
    CHECK(publish.current(post));
    publish.cancel();  // publishing turned off, or another directory
    CHECK(!publish.current(post));
    CHECK(!publish.current(0));
    CHECK(publish.current(publish.begin()));
}
EI_TEST_CASE(netmenuScaling, "netmenu monster scaling as MobScaling.factors") {
    CHECK(mobScale(0, 4).health == 1.f && mobScale(0, 4).damage == 1.f);
    CHECK(near(mobScale(1, 2).health, 1.25f) && near(mobScale(1, 2).damage, 1.125f));
    CHECK(near(mobScale(2, 3).health, 2.f) && near(mobScale(2, 3).damage, 1.5f));
    CHECK(near(mobScale(3, 2).health, 2.f) && near(mobScale(3, 2).damage, 1.5f));
    CHECK(mobScale(3, 1).health == 1.f);
    CHECK(mobScale(99, 0).health == 1.f);
}
EI_TEST_CASE(netmenuQuick, "quick commands choose a slot independently of the requesting seat") {
    CHECK(quickCommand(true, false) == PermSave);
    CHECK(quickCommand(true, true) == PermSave);
    CHECK(quickCommand(false, false) == PermLoad);
    CHECK(quickCommand(false, true) == GuestLoadLatest);
    for (int wire = 0; wire <= 255; ++wire) {
        const int expected = wire == PermSave ? PermSave : (wire == PermLoad || wire == GuestLoadLatest) ? PermLoad : 0;
        CHECK(commandPermission(wire) == expected);
    }
}
EI_TEST_CASE(netmenuPermissions, "netmenu guest permissions by name key") {
    auto p = Permissions::defaults(1, 2);  // Pause only, Load only.
    CHECK(p.defaultMask == (PermPause | PermLoad));
    CHECK(p.mask(0, "") == PermAll);
    CHECK(p.mask(3, "") == 0);
    CHECK(p.allows(3, "guest", PermPause) && !p.allows(3, "guest", PermSave));
    p.set("guest", p.mask(3, "guest"), PermSave, true);
    CHECK(p.allows(3, "guest", PermSave) && p.allows(3, "guest", PermPause));
    p.set("guest", p.mask(3, "guest"), PermPause, false);
    CHECK(!p.allows(3, "guest", PermPause));
    CHECK(p.allows(4, "other", PermPause));
}
EI_TEST_CASE(netmenuServerPermissions, "server checkpoint is writable during play and only restorable after defeat") {
    const auto active = Permissions::server(true, true);
    const auto transient = Permissions::server(false, false);
    for (const int player : {0, 3}) {
        CHECK(active.mask(player, "seat") == (PermPause | PermSave));
        CHECK(active.mask(player, "seat", true) == (PermPause | PermLoad));
        CHECK(transient.mask(player, "seat") == 0);
        CHECK(transient.mask(player, "seat", true) == PermLoad);
    }
    CHECK(active.mask(3, "", true) == 0);
    CHECK(Permissions::defaults(1, 1).mask(0, "", true) == PermAll);
    CHECK(Permissions::defaults(1, 1).mask(3, "seat", true) == (PermPause | PermSave));
}
EI_TEST_CASE(netmenuChat, "netmenu chat keeps twelve lines for twenty seconds") {
    ChatLog log;
    log.add(0, {"Anna: one", "two"}, 4, 2);
    CHECK(log.lines().size() == 2 && log.lines()[0].head == 4 && log.lines()[1].head == 0);
    for (int i = 0; i < 20; ++i) log.add(100, {"x"}, 0, 1);
    CHECK(log.lines().size() == size_t(ChatLines));
    log.tick(100 + ChatLifeMs);
    CHECK(log.lines().size() == size_t(ChatLines));
    log.tick(101 + ChatLifeMs);
    CHECK(log.lines().empty());
    const auto c = colour(0);
    CHECK(c[0] == 1.f && c[1] == 0.f && c[2] == 0.f);
    CHECK(coopClasses().size() == 10);
}
EI_TEST_CASE(netmenuLeaseTravel, "coop world lease hands a loaded world to the next zone") {
    ei::coopworld::Lease lease;
    CHECK(lease.begin(10, 1) && lease.adopt(1, 10, 20) && lease.complete(20));
    CHECK(!lease.beginTravel(10, 2));
    CHECK(!lease.beginTravel(20, 0));
    CHECK(lease.beginTravel(20, 2));
    CHECK(lease.phase() == ei::coopworld::Phase::Loading && lease.holdSource(20));
    CHECK(!lease.beginTravel(20, 3));
    CHECK(lease.adopt(2, 20, 30) && lease.complete(30) && lease.phase() == ei::coopworld::Phase::Loaded);
    ei::coopworld::Lease fresh;
    CHECK(!fresh.beginTravel(0, 1));
}
// Port audit AUD-3fbf6f2: the router is the default route's gateway, not the first adapter's address with .1.
EI_TEST_CASE(netmenuRouterGateway, "router gateway from the routing table as UpnpPort.default_gateway") {
    using namespace ei::upnp;
    const auto ip = [](int a, int b, int c, int d) { return uint32_t(a) << 24 | uint32_t(b) << 16 | uint32_t(c) << 8 | uint32_t(d); };
    // A .254 router, and a VPN's default route with a worse metric.
    std::vector<Route> routes = {
        {ip(192, 168, 1, 0), ip(255, 255, 255, 0), 0, 5, false},
        {0, 0, ip(10, 8, 0, 1), 50, true},
        {0, 0, ip(192, 168, 1, 254), 25, true},
    };
    CHECK(defaultGateway(routes) == "192.168.1.254");
    // A virtual adapter listed before the routed one: the local address is the one in the gateway's /24.
    const std::vector<std::string> locals = {"172.22.16.1", "192.168.56.1", "192.168.1.37"};
    CHECK(localFor("192.168.1.254", locals) == "192.168.1.37");
    CHECK(localFor("", locals) == "192.168.56.1");
    CHECK(localFor("", {}) == "127.0.0.1");
    // No default route: the private LAN address with .1, 192.168 before 172.16/12.
    CHECK(defaultGateway({routes[0]}).empty());
    CHECK(fallbackGateway({"172.22.16.1", "10.0.0.7"}) == "10.0.0.1");
    CHECK(fallbackGateway(locals) == "192.168.56.1");
    CHECK(fallbackGateway({}).empty());
    // /proc/net/route as Linux writes it.
    const std::string proc =
        "Iface\tDestination\tGateway \tFlags\tRefCnt\tUse\tMetric\tMask\t\tMTU\tWindow\tIRTT\n"
        "eth0\t00000000\tFE01A8C0\t0003\t0\t0\t100\t00000000\t0\t0\t0\n"
        "eth0\t0001A8C0\t00000000\t0001\t0\t0\t100\t00FFFFFF\t0\t0\t0\n";
    const auto parsed = procRoutes(proc);
    CHECK(parsed.size() == 2 && parsed[1].destination == ip(192, 168, 1, 0) && parsed[1].mask == ip(255, 255, 255, 0));
    CHECK(defaultGateway(parsed) == "192.168.1.254");
}
EI_TEST_CASE(netmenuUpnp, "router requests and answers as UpnpPort") {
    using namespace ei::upnp;
    CHECK(location("HTTP/1.1 200 OK\r\nCache-Control: x\r\nLocation: http://192.168.0.1:80/igd.xml\r\nST: y\r\n\r\n") == "http://192.168.0.1:80/igd.xml");
    CHECK(location("HTTP/1.1 200 OK\r\n\r\n").empty());
    const std::string xml = "<root><service><serviceType>urn:schemas-upnp-org:service:Layer3:1</serviceType><controlURL>/x</controlURL></service>"
        "<service><serviceType>urn:schemas-upnp-org:service:WANIPConnection:1</serviceType><controlURL>/ctl/ip</controlURL></service></root>";
    auto c = control(xml, "http://192.168.0.1:80/igd.xml");
    CHECK(c.valid() && c.url == "http://192.168.0.1:80/ctl/ip" && c.service == "urn:schemas-upnp-org:service:WANIPConnection:1");
    CHECK(!control("<root/>", "http://a/b").valid());
    CHECK(soapBody("S", "A", "<x/>").find("<u:A xmlns:u=\"S\"><x/></u:A>") != std::string::npos);
    CHECK(mapArguments(27015, "192.168.0.5").find("<NewInternalPort>27015</NewInternalPort>") != std::string::npos);
    CHECK(!publicAddress("192.168.1.1") && !publicAddress("10.0.0.1") && !publicAddress("100.64.0.1") && !publicAddress("172.20.0.1") && !publicAddress("127.0.0.1") && !publicAddress("nope"));
    CHECK(publicAddress("203.0.113.7") && publicAddress("172.32.0.1"));
    const auto map = pmpMap(27015, Lifetime);
    CHECK(map.size() == 12 && map[1] == 1 && ((map[4] << 8) | map[5]) == 27015 && ((map[6] << 8) | map[7]) == 27015);
    CHECK(pmpMap(27015, 0)[6] == 0);
    std::string ip;
    CHECK(pmpExternalAnswer({0, 128, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4}, ip) && ip == "1.2.3.4");
    CHECK(!pmpExternalAnswer({0, 128, 0, 1, 0, 0, 0, 0, 1, 2, 3, 4}, ip));
    int ext = 0;
    CHECK(pmpMapAnswer({0, 129, 0, 0, 0, 0, 0, 0, 0, 0, 0x69, 0x87, 0, 0, 0, 0}, ext) && ext == 27015);
    const auto pcp = pcpMap(27015, Lifetime, {192, 168, 0, 5}, {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12});
    CHECK(pcp.size() == 60 && pcp[0] == 2 && pcp[1] == 1 && pcp[20] == 192 && pcp[36] == 17);
    std::vector<uint8_t> answer(60, 0);
    answer[0] = 2;
    answer[1] = 0x81;
    answer[42] = 0x69;
    answer[43] = 0x87;
    answer[54] = answer[55] = 0xff;
    answer[56] = 203;
    answer[59] = 7;
    CHECK(pcpAnswer(answer, ext, ip) && ext == 27015 && ip == "203.0.0.7");
    {
        // AUD-594f826: six lines per sender in any 4 s; another sender's lines still pass; the window slides.
        ei::netmenu::ChatBudget budget;
        int sent = 0;
        for (int i = 0; i < 10; ++i) sent += budget.admit(1, 0.1 * i) ? 1 : 0;
        CHECK(sent == 6);
        CHECK(budget.admit(2, 0.9) && budget.admit(0, 0.9));
        CHECK(!budget.admit(1, 3.9) && budget.admit(1, 4.05) && !budget.admit(1, 4.06));
    }
    // AUD-826afd6: each departure reason has its own line.
    CHECK(std::string(ei::netmenu::playerNoticeLine(ei::netmenu::PlayerNotice::Kicked)) == "Player %s has been expelled from the game");
    CHECK(std::string(ei::netmenu::playerNoticeLine(ei::netmenu::PlayerNotice::Banned)) == "Player %s is forbidden to join the game");
    CHECK(std::string(ei::netmenu::playerNoticeLine(ei::netmenu::PlayerNotice::Left)) == "Player %s left the game");
    CHECK(std::string(ei::netmenu::playerNoticeLine(ei::netmenu::PlayerNotice::Joined)) == "Player %s connected to the game");
    // AUD-e9453db: a PCP answer is no NAT-PMP answer; a PCP lease is removed by PCP with its nonce.
    CHECK(!pmpMapAnswer(answer, ext));
    RouterLease lease;
    lease.pcp = true;
    lease.client = {192, 168, 0, 5};
    lease.nonce = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12};
    const auto removal = leaseRemoval(lease, 27015);
    CHECK(removal.size() == 60 && removal[0] == 2 && removal[1] == 1 && removal[4] == 0 && removal[7] == 0);
    bool sameNonce = true;
    for (int i = 0; i < 12; ++i) sameNonce = sameNonce && removal[size_t(24 + i)] == lease.nonce[size_t(i)];
    CHECK(sameNonce && removal[20] == 192);
    CHECK(removal[40] == 0x69 && removal[41] == 0x87 && removal[42] == 0 && removal[43] == 0);
    lease.pcp = false;
    CHECK(leaseRemoval(lease, 27015) == pmpMap(27015, 0));
}

EI_TEST_CASE(testNetmenuChatWrapWidth, "AUD-3868a0b: chat rows wrap to the width left beside the unit panel") {
    using namespace ei::netmenu;
    // 800x600: the left edge at 190 px (228/720 of the height), 600 units left (before: 780, running off the view).
    CHECK(std::fabs(chatLeft(800, 600) - 190.0f) < 0.01f && std::fabs(chatWrapWidth(800, 600) - 600.0f) < 0.01f);
    // A narrow portrait window: 227 units.
    CHECK(std::fabs(chatWrapWidth(360, 800) - 227.04f) < 0.1f);
    // Wide views keep the original 780.
    CHECK(chatWrapWidth(1920, 1080) == 780.0f && chatWrapWidth(3840, 2160) == 780.0f);
    // The left edge is never left of the frame's x 10.
    CHECK(chatLeft(3840, 2160) >= 3840 * 0.5f - 400.0f * 3.6f + 36.0f - 0.01f);
}

EI_TEST_CASE(netmenuSavedClass, "AUD-891073e: the saved co-op class is a prototype, found in the open edition's list") {
    const auto& all = coopClasses();
    CHECK(classIndex(all, "Human Mercenary Kania Paladin") == 6);
    CHECK(classIndex(all, all[0]) == 0);
    // A list without the saved class (another edition) falls back to the first class, not to the old index.
    const std::vector<std::string> fewer{all[0], all[1], all[2], all[3], all[4], all[5], all[6], all[7]};
    CHECK(classIndex(fewer, "Human Mercenary Hadagan Rogue") == 0);
    // The same class at another place in a shorter list keeps the class.
    const std::vector<std::string> shifted{all[0], all[6]};
    CHECK(classIndex(shifted, "Human Mercenary Kania Paladin") == 1);
    CHECK(classIndex(all, "") == 0);
}
