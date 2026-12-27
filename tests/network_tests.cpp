// Tests of the connection between two players. They stay inside this computer,
// except with --network, which also asks everyone on the local network.
#include <functional>
#include <thread>

#include "check.h"
#include "crowd.h"
#include "network.h"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#define closesocket ::close
#endif

using namespace mpx;
using Step = Connection::Step;
using Reach = Connection::Reach;
using Clock = std::chrono::steady_clock;

// Differs every time, as several runs may meet on one computer.
static const std::string kRun = " " + std::to_string(Clock::now().time_since_epoch().count() / 1000 % 1000000);

static bool waitFor(const std::function<bool()>& f, int ms = 6000) {
    for (const auto end = Clock::now() + std::chrono::milliseconds(ms); Clock::now() < end;) {
        if (f()) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    return false;
}

static std::unique_ptr<Connection> make(bool waits, const std::string& name, Reach reach = Reach::ThisComputer) {
    return std::make_unique<Connection>(waits, reach, name, "Test game");
}

// Both sides have to be asked, as each only moves then.
static bool bothOpen(Connection& a, Connection& b) {
    return waitFor([&] {
        const Step x = a.step(), y = b.step();
        return x == Step::Open && y == Step::Open;
    });
}

// Other tests may be waiting for players at the same time.
static u64 find(Connection& c, const std::string& name) {
    u64 id = 0;
    waitFor([&] {
        for (const Player& p : c.players())
            if (p.name == name) id = p.id;
        return id != 0;
    });
    return id;
}

static std::string read(Connection& c, size_t size) {
    std::string s;
    waitFor([&] {
        u8 b[4096];
        while (const size_t n = c.receive(b, std::min(sizeof b, size - s.size()))) s.append(b, b + n);
        return s.size() >= size;
    });
    return s;
}
static bool say(Connection& c, const std::string& s) { return c.send(reinterpret_cast<const u8*>(s.data()), s.size()); }

static void testMeet() {
    auto host = make(true, "Anna \xC4\x8D" + kRun), guest = make(false, "Bob");
    CHECK(host->step() == Step::Waiting);
    CHECK(host->state() == Link::State::Waiting);
    std::vector<Player> seen;
    CHECK(waitFor([&] {
        host->step();
        for (const Player& p : guest->players())
            if (p.name == "Anna \xC4\x8D" + kRun) return seen.push_back(p), true;
        return false;
    }));
    CHECK_EQ(seen.at(0).game, "Test game");
    guest->join(12345); // not there
    CHECK(guest->step() == Step::Searching);
    guest->join(seen[0].id);
    CHECK(bothOpen(*host, *guest));
    CHECK_EQ(host->partner(), "Bob");
    CHECK_EQ(guest->partner(), "Anna \xC4\x8D" + kRun);

    CHECK(say(*guest, "one"));
    CHECK(say(*host, "two"));
    CHECK_EQ(read(*host, 3), "one");
    CHECK_EQ(read(*guest, 3), "two");
    CHECK_EQ(guest->available(), size_t(0));

    // Far more than fits at once arrives complete and in order.
    std::string sent, got;
    CHECK(waitFor([&] {
        for (bool moving = true; moving && got.size() < 2000000;) {
            std::string part;
            for (int i = 0; i < 5000; i++) part.push_back(char((sent.size() + size_t(i)) * 7919 >> 8));
            moving = sent.size() < 2000000 && say(*host, part);
            if (moving) sent += part;
            u8 b[3000];
            const size_t n = guest->receive(b, sizeof b);
            got.append(b, b + n);
            moving = moving || n;
        }
        host->step();
        return got.size() >= 2000000;
    }, 15000));
    CHECK(got == sent);

    // Without a reader it stops taking more instead of growing for ever.
    size_t taken = 0;
    for (int i = 0; i < 20000 && say(*host, std::string(1000, 'x')); i++) taken += 1000;
    CHECK(taken < 20000000);
    std::string rest;
    CHECK(waitFor([&] {
        host->step();
        rest += read(*guest, std::min<size_t>(taken - rest.size(), 50000));
        return rest.size() >= taken;
    }, 15000));
    CHECK_EQ(rest.size(), taken);

    // The last words arrive although the speaker has gone.
    CHECK(say(*host, "bye"));
    std::thread leaving([&] { host->close(); });
    CHECK(waitFor([&] { return guest->step() == Step::Closed; }));
    leaving.join();
    CHECK(guest->left());
    CHECK(!host->left());
    CHECK_EQ(read(*guest, 3), "bye");
    CHECK(say(*guest, "?")); // nobody is listening, and nothing breaks
    CHECK_EQ(guest->available(), size_t(0));
}

static void testSeveral() {
    auto a = make(true, "First" + kRun), b = make(true, "Second" + kRun), guest = make(false, "Guest"), late = make(false, "Late");
    auto keep = [&] { return a->step(), b->step(), false; };
    waitFor(keep, 1000);
    const u64 second = [&] {
        u64 id = 0;
        waitFor([&] {
            keep();
            for (const Player& p : guest->players())
                if (p.name == "Second" + kRun) id = p.id;
            return id != 0;
        });
        return id;
    }();
    u64 same = 0;
    waitFor([&] {
        keep();
        for (const Player& p : late->players())
            if (p.id == second) same = p.id;
        return same != 0;
    });
    CHECK(second && same);
    guest->join(second);
    CHECK(bothOpen(*b, *guest));
    CHECK(a->step() == Step::Waiting);
    late->join(same); // too late
    CHECK(waitFor([&] { return late->step() == Step::Closed; }));
    CHECK(!late->problem().empty());
    CHECK(guest->step() == Step::Open);
    // Who gives up disappears from the lists.
    auto other = make(false, "Other");
    CHECK(waitFor([&] { a->step(); return !other->players().empty(); }));
    a->close();
    CHECK(waitFor([&] {
        for (const Player& p : other->players())
            if (p.name == "First" + kRun) return false;
        return true;
    }));
}

// One host and seven guests, who all pick it from their lists at once
static void testCrowd() {
    const std::string name = "Party" + kRun;
    std::vector<std::shared_ptr<Connection>> made;
    Crowd host(true, [&](bool, Link* before) {
        auto* old = dynamic_cast<Connection*>(before);
        made.push_back(old ? std::make_shared<Connection>(*old) : std::make_shared<Connection>(true, Reach::ThisComputer, name, "Test game"));
        return made.back();
    });
    std::vector<std::unique_ptr<Connection>> guests;
    std::vector<bool> joined(8);
    for (int i = 0; i < 7; i++) guests.push_back(make(false, "Guest " + std::to_string(i)));
    auto all = [&](size_t count) {
        return waitFor([&] {
            host.state();
            size_t open = 0;
            for (size_t i = 0; i < guests.size(); i++) {
                if (guests[i]->step() == Step::Searching)
                    for (const Player& p : guests[i]->players())
                        if (p.name == name && !joined[i]) joined[i] = true, guests[i]->join(p.id);
                open += guests[i]->step() == Step::Open;
            }
            return open == count;
        }, 12000);
    };
    CHECK(all(7));
    s32 id = 0;
    u32 sign = 0;
    int came = 0;
    CHECK(waitFor([&] {
        host.state();
        while (host.news(id, sign)) came += sign == Crowd::Joined;
        return came == 7;
    }));
    for (auto& g : guests) CHECK_EQ(g->partner(), name);
    // No room, so nobody finds it any more.
    auto late = make(false, "Late");
    waitFor([&] { return host.state(), late->step(), false; }, 900);
    for (const Player& p : late->players()) CHECK(p.name != name);

    // Everybody says something and gets an answer of its own.
    for (size_t i = 0; i < 7; i++) CHECK(say(*guests[i], std::string(1, char('a' + i))));
    int heard = 0;
    CHECK(waitFor([&] {
        host.state();
        for (u8 b; host.receive(&b, 1);) heard++, host.aim(host.from()), host.send(&b, 1);
        return heard == 7;
    }));
    for (size_t i = 0; i < 7; i++) CHECK_EQ(read(*guests[i], 1), std::string(1, char('a' + i)));

    // Somebody leaves, and the one who was late finds the free place.
    guests[2]->close();
    CHECK(waitFor([&] { return host.state(), host.news(id, sign); }));
    CHECK_EQ(sign, u32(Crowd::Left));
    guests[2] = std::move(late);
    joined[2] = false;
    CHECK(all(7));
    const s32 freed = id;
    CHECK(waitFor([&] { return host.state(), host.news(id, sign); }));
    CHECK_EQ(id, freed);
    host.close();
    for (auto& g : guests) CHECK(waitFor([&] { return g->step() == Step::Closed; }));
}

// A game may also open one connection after the other. The host has the same
// id each time, and may be at another port.
static void testOneByOne() {
    const std::string name = "Again" + kRun;
    auto host = [&] { return std::make_unique<Connection>(true, Reach::ThisComputer, name, "Test game", std::hash<std::string>()(kRun) | 1); };
    std::vector<std::unique_ptr<Connection>> hosts, guests;
    for (int i = 0; i < 3; i++) guests.push_back(make(false, "Guest"));
    for (size_t i = 0; i < 3; i++) {
        hosts.push_back(host());
        CHECK(hosts[i]->step() == Step::Waiting);
        std::thread helper([&] { waitFor([&] { return hosts[i]->step() == Step::Open; }, 9000); });
        const u64 id = find(*guests[i], name);
        waitFor([&] { return guests[i]->players(), false; }, 800); // until it has heard of the new port
        guests[i]->join(id);
        CHECK(waitFor([&] { return guests[i]->step() == Step::Open; }));
        helper.join();
    }
    for (size_t i = 0; i < 3; i++) {
        CHECK(say(*hosts[i], std::to_string(i)));
        CHECK_EQ(read(*guests[i], 1), std::to_string(i));
    }
}

// Strangers that talk nonsense do not disturb a waiting player.
static void testStrangers() {
    auto host = make(true, "Calm" + kRun);
    u16 port = 0;
    sockaddr_in a = {};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const std::string noise[] = {"GET / HTTP/1.1\r\n\r\n", "", "MPXB", std::string("MPXB\x01\x03\xFF", 7), std::string("MPXB\x02\x03", 6),
                                 std::string("MPXB\x01\x03", 6) + "12345678\x01" "A\x01" "B" /* looks for somebody else */, std::string(5000, '\xFF')};
    for (u16 i = 0; i < Connection::kPorts; i++)
        for (const std::string& s : noise) {
            a.sin_port = htons(u16(Connection::kFirstPort + i));
            const auto udp = socket(AF_INET, SOCK_DGRAM, 0);
            sendto(udp, s.data(), int(std::min<size_t>(s.size(), 1000)), 0, reinterpret_cast<sockaddr*>(&a), sizeof a);
            closesocket(udp);
        }
    // Its own port: the one that disappears when it closes would be hard to
    // tell, so ask it.
    {
        const auto udp = socket(AF_INET, SOCK_DGRAM, 0);
        const std::string question = std::string("MPXB\x01\x01", 6) + "12345678";
        for (u16 i = 0; i < Connection::kPorts; i++) {
            a.sin_port = htons(u16(Connection::kFirstPort + i));
            sendto(udp, question.data(), int(question.size()), 0, reinterpret_cast<sockaddr*>(&a), sizeof a);
        }
        for (int i = 0; i < 8 && !port; i++) {
            host->step();
            char b[512];
            sockaddr_in from = {};
#ifdef _WIN32
            int size = sizeof from;
            DWORD patience = 500;
#else
            socklen_t size = sizeof from;
            timeval patience = {0, 500000};
#endif
            setsockopt(udp, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&patience), sizeof patience);
            const int n = int(recvfrom(udp, b, sizeof b, 0, reinterpret_cast<sockaddr*>(&from), &size));
            if (n > 0 && std::string(b, b + n).find("Calm" + kRun) != std::string::npos) port = ntohs(from.sin_port);
        }
        closesocket(udp);
    }
    CHECK(port != 0);
    for (const std::string& s : noise) {
        a.sin_port = htons(port);
        const auto tcp = socket(AF_INET, SOCK_STREAM, 0);
        CHECK(connect(tcp, reinterpret_cast<sockaddr*>(&a), sizeof a) == 0);
        send(tcp, s.data(), int(s.size()), 0);
        for (int i = 0; i < 10; i++) host->step(), std::this_thread::sleep_for(std::chrono::milliseconds(2));
        closesocket(tcp);
        for (int i = 0; i < 10; i++) CHECK(host->step() == Step::Waiting), std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    auto guest = make(false, "Friend");
    std::thread helper([&] { waitFor([&] { return host->step() == Step::Open; }, 12000); });
    guest->join(find(*guest, "Calm" + kRun));
    CHECK(waitFor([&] { return guest->step() == Step::Open; }));
    helper.join();
    CHECK_EQ(host->partner(), "Friend");
}

static void testNames() {
    auto host = make(true, "A\n\x01very" + kRun + " \xC4\x8D\xC4\x8D\xC4\x8D\xC4\x8D\xC4\x8D\xC4\x8D\xC4\x8D\xC4\x8D\xC4\x8D\xC4\x8D\xC4\x8D\xC4\x8D\xC4\x8D\xC4\x8D\xC4\x8D\xC4\x8D"), guest = make(false, "");
    std::string name;
    CHECK(waitFor([&] {
        host->step();
        for (const Player& p : guest->players())
            if (p.name.compare(0, 5 + kRun.size(), "Avery" + kRun) == 0) return name = p.name, guest->join(p.id), true;
        return false;
    }));
    CHECK(name.size() <= 40);
    CHECK(decodeUtf8(name).back() == 0x10D); // not cut inside a letter
    CHECK(bothOpen(*host, *guest));
    CHECK_EQ(host->partner(), "Player");
    CHECK(!computerName().empty());
    guest.reset(); // simply gone
    CHECK(waitFor([&] { return host->step() == Step::Closed; }));
    CHECK(host->left());
}

static void testPlacesToAsk() {
    CHECK_EQ(Connection::neighbours(Reach::ThisComputer).size(), size_t(1));
    CHECK(Connection::neighbours(Reach::Network).size() >= 2);
}

// A question sent to everyone on the network, not to this computer, is heard.
static void testLocalNetwork() {
    auto host = make(true, "Networked" + kRun, Reach::Network);
    CHECK(host->step() == Step::Waiting);
    int answers = 0;
    for (u32 ip : Connection::neighbours(Reach::Network)) {
        if (ip >> 24 == 127) continue;
        const auto udp = socket(AF_INET, SOCK_DGRAM, 0);
        const int on = 1;
        setsockopt(udp, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&on), sizeof on);
        const std::string question = std::string("MPXB\x01\x01", 6) + "12345678";
        sockaddr_in a = {};
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(ip);
        for (u16 i = 0; i < Connection::kPorts; i++) {
            a.sin_port = htons(u16(Connection::kFirstPort + i));
            sendto(udp, question.data(), int(question.size()), 0, reinterpret_cast<sockaddr*>(&a), sizeof a);
        }
        std::thread helper([&] { waitFor([&] { return host->step(), false; }, 400); });
        helper.join();
#ifdef _WIN32
        DWORD patience = 300;
#else
        timeval patience = {0, 300000};
#endif
        setsockopt(udp, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&patience), sizeof patience);
        char b[512];
        const int n = int(recv(udp, b, sizeof b, 0));
        const bool heard = n > 0 && std::string(b, b + n).find("Networked" + kRun) != std::string::npos;
        std::cout << "  " << (ip >> 24) << "." << (ip >> 16 & 255) << "." << (ip >> 8 & 255) << "." << (ip & 255) << (heard ? " answered" : " silent") << "\n";
        answers += heard;
        closesocket(udp);
    }
    CHECK(answers > 0);
}

int main(int argc, char** argv) {
    if (argc > 1 && std::string(argv[1]) == "--network") {
        const std::pair<const char*, void (*)()> tests[] = {{"local network", testLocalNetwork}};
        return runTests(tests);
    }
    const std::pair<const char*, void (*)()> tests[] = {
        {"two players", testMeet}, {"several players", testSeveral}, {"crowd", testCrowd}, {"one by one", testOneByOne}, {"strangers", testStrangers}, {"names", testNames}, {"places to ask", testPlacesToAsk},
    };
    return runTests(tests);
}
