// Tests of connections over the internet, with servers on this computer.
#include "web_server.h"

#include "check.h"
#include "online.h"

using namespace mpx;
using Step = Online::Step;
using R = OnlineRequest;

static R web(const std::string& url, R::Method method = R::Get, bool noData = true) {
    R r;
    r.kind = R::Web, r.name = url, r.method = method, r.noData = noData;
    return r;
}
static R plain(R::Kind kind, const std::string& name, u16 port, bool waits = false) {
    R r;
    r.kind = kind, r.name = name, r.port = port, r.waits = waits;
    return r;
}
static std::unique_ptr<Online> make(const R& r, const std::string& servers = "", bool allow = true) {
    auto o = std::make_unique<Online>(r, ServerList(servers), "1.2.3");
    if (allow) o->allow();
    return o;
}
static bool say(Online& o, const std::string& s) { return o.send(reinterpret_cast<const u8*>(s.data()), s.size()); }
static std::string read(Online& o, size_t size = 1 << 24) {
    std::string s;
    std::vector<u8> b(5000);
    waitFor([&] {
        const bool over = o.state() == Link::State::Closed;
        size_t n = 1;
        while (s.size() < size && (n = o.receive(b.data(), std::min(b.size(), size - s.size()))) > 0) s.append(b.data(), b.data() + n);
        return over || s.size() >= size;
    });
    return s;
}
struct Answer {
    u32 code = 0, length = 0;
    std::string body;
};
static Answer get(Online& o) {
    Answer a;
    if (!waitFor([&] { return o.state() != Link::State::Waiting; })) return a;
    o.finish();
    waitFor([&] {
        const bool over = o.state() == Link::State::Closed;
        return o.answer(a.code, a.length) || over;
    });
    a.body = read(o);
    return a;
}
static bool has(const std::string& s, const std::string& part) { return s.find(part) != std::string::npos; }

static void testPlaces() {
    CHECK_EQ(make(web("http://WWW.Foo.com/cgi-bin/x?id=1"), "", false)->place(), "www.foo.com");
    CHECK_EQ(make(web("HTTP://foo.com:8080"), "", false)->place(), "foo.com:8080");
    CHECK_EQ(make(web("foo.com?x"), "", false)->place(), "foo.com");
    CHECK_EQ(make(plain(R::Tcp, "10.0.0.1", 6666), "", false)->place(), "10.0.0.1:6666");
    CHECK_EQ(make(plain(R::Tcp, "", 6666, true), "", false)->place(), ":6666");
    CHECK_EQ(make(plain(R::Udp, "", 7), "", false)->place(), ":7");
    for (const R& bad : {web("https://foo.com/"), web("ftp://foo.com/"), web(""), web("http:///x"), web("http://a b/"), web("http://good.com@evil.com/"),
                         web("http://foo.com:0/"), web("http://foo.com:99999/"), web("http://foo.com:1x/"), web("http://foo\r\n.com/"), web("http://" + std::string(101, 'a') + "/"),
                         plain(R::Tcp, "", 5), plain(R::Tcp, "foo.com", 0), plain(R::Tcp, "foo com", 5), plain(R::Tcp, "", 0, true)}) {
        auto o = make(bad);
        CHECK(o->step() == Step::Closed);
        CHECK(!o->problem().empty());
    }
    const std::string list = "# note\r\nOld.com = new.org\r\n a.b=1.2.3.4:81 # why\nbroken\n= x\nx =\ny = z:0\n";
    auto o = make(web("http://old.com:90/"), list, false);
    CHECK_EQ(o->place(), "new.org:90");
    CHECK_EQ(o->instead(), "old.com");
    CHECK_EQ(make(plain(R::Tcp, "A.b", 6), list, false)->place(), "1.2.3.4:81");
    CHECK_EQ(make(plain(R::Tcp, "y", 6), list, false)->place(), "y:6");
    CHECK(!ServerList(ServerList::kExample).find("www.old-server.com"));
}

static void testRequests() {
    WebServer s({"HTTP/1.1 200 OK\r\nContent-Length: 5\r\nX-Score: 7\r\n\r\nhello and more", "HTTP/1.0 404 Not Found\r\n\r\nno", "HTTP/1.1 200 OK\r\nContent-Length: 0\r\n\r\n",
                 "HTTP/1.1 201 Created\r\nContent-Length: 2\r\n\r\nok", "HTTP/1.1 200 OK\r\nContent-Length: 1234\r\n\r\n"});
    auto o = make(web(s.url("/a b?x=\r\ny#part")));
    Answer a = get(*o);
    CHECK_EQ(a.code, 200u);
    CHECK_EQ(a.length, 5u);
    CHECK_EQ(a.body, "hello");
    CHECK(has(o->headers(), "X-Score: 7\r\n"));
    CHECK_EQ(o->problem(), "");
    std::string r = s.request(0);
    CHECK_EQ(r, "GET /a%20b?x=%0D%0Ay HTTP/1.1\r\nHost: 127.0.0.1:" + std::to_string(s.port) + "\r\nConnection: close\r\nUser-Agent: Mophoenix/1.2.3\r\n\r\n");

    o = make(web(s.url("/none")));
    a = get(*o);
    CHECK_EQ(a.code, 404u);
    CHECK_EQ(a.length, 2u); // told by the end of the connection
    CHECK_EQ(a.body, "no");

    // Sent and forgotten, as for a score
    o = make(web(s.url("/score?points=1000"), R::Post));
    CHECK(waitFor([&] { return o->step() == Step::Open; }));
    o->close();
    CHECK(has(s.request(2), "POST /score?points=1000 HTTP/1.1\r\n"));
    CHECK(has(s.request(2), "Content-Length: 0\r\n"));

    // With content, through a list of servers: the new one hears the old name
    o = make(web("http://www.gone.example/post", R::Post, false), "www.gone.example = 127.0.0.1:" + std::to_string(s.port));
    CHECK(waitFor([&] { return o->step() == Step::Open; }));
    CHECK(o->writable());
    CHECK_EQ(o->available(), 0u); // nothing said yet, so nothing is sent
    o->setHeaders("Content-Type: text/plain\r\nHost: other\r\ncontent-length: 99\r\nUser-Agent: Phone\r\nbroken\r\nX-A: 1");
    say(*o, "one "), say(*o, "two");
    a = get(*o);
    CHECK_EQ(a.code, 201u);
    CHECK_EQ(a.body, "ok");
    CHECK(!o->writable());
    CHECK_EQ(s.request(3), "POST /post HTTP/1.1\r\nHost: www.gone.example\r\nConnection: close\r\nContent-Type: text/plain\r\nUser-Agent: Phone\r\nX-A: 1\r\nContent-Length: 7\r\n\r\none two");

    o = make(web(s.url("/"), R::Head));
    a = get(*o);
    CHECK_EQ(a.length, 1234u);
    CHECK_EQ(a.body, "");
}

static void testAnswers() {
    std::string big;
    for (int i = 0; i < 300000; i++) big += char('a' + i % 26);
    const std::string chunks = "HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Length: 3\r\n\r\n5;x=y\r\nhello\r\nA\r\n, everyone\r\n0\r\nMore: 1\r\n\r\n";
    {
        WebServer s({chunks, "HTTP/1.1 200 OK\r\nContent-Length: 4\r\n\r\nslow"}, 1);
        Answer a = get(*make(web(s.url("/"))));
        CHECK_EQ(a.code, 200u);
        CHECK_EQ(a.length, 15u);
        CHECK_EQ(a.body, "hello, everyone");
        CHECK_EQ(get(*make(web(s.url("/")))).body, "slow");
    }
    WebServer s({"HTTP/1.1 200 OK\r\nContent-Length: 300000\r\n\r\n" + big, "HTTP/1.1 200 OK\r\n\r\n" + big, "HTTP/1.1 200 OK\r\n\r\n" + big + big + big + big,
                 "HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\ncut", "", "nonsense\r\n\r\n", "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\nzz\r\n"});
    Answer a = get(*make(web(s.url("/"))));
    CHECK_EQ(a.length, 300000u);
    CHECK(a.body == big);
    a = get(*make(web(s.url("/"))));
    CHECK_EQ(a.length, 300000u);
    CHECK(a.body == big);
    a = get(*make(web(s.url("/")))); // too long to wait for its end
    CHECK_EQ(a.length, 0u);
    CHECK(a.body == big + big + big + big);
    a = get(*make(web(s.url("/"))));
    CHECK_EQ(a.code, 200u);
    CHECK_EQ(a.body, "cut");
    for (int i = 0; i < 3; i++) {
        auto o = make(web(s.url("/")));
        a = get(*o);
        CHECK_EQ(a.body, "");
        CHECK(o->step() == Step::Closed);
        CHECK_EQ(o->problem(), "127.0.0.1 gave no proper answer");
    }

    // Damaged answers
    std::vector<std::string> bad;
    u32 seed = 7;
    auto random = [&] { return seed = seed * 1664525 + 1013904223, seed >> 8; };
    for (int i = 0; i < 300; i++) {
        std::string b = i % 2 ? chunks : "HTTP/1.1 200 OK\r\nContent-Length: 12\r\nA: b\r\n\r\nhello, world";
        for (u32 n = 1 + random() % 4; n; n--) b[random() % b.size()] = random() % 3 ? char(random()) : "\r\n:0 9"[random() % 6];
        bad.push_back(b.substr(0, random() % 4 ? b.size() : random() % b.size()));
    }
    std::atomic<int> fine{0}, closed{0};
    std::vector<std::thread> threads;
    for (size_t part = 0; part < 4; part++)
        threads.emplace_back([&, part] {
            WebServer damaged(std::vector<std::string>(bad.begin() + ptrdiff_t(part) * 75, bad.begin() + ptrdiff_t(part + 1) * 75));
            for (int i = 0; i < 75; i++) {
                auto o = make(web(damaged.url("/")));
                fine += get(*o).code == 200;
                closed += o->step() == Step::Closed;
            }
        });
    for (auto& t : threads) t.join();
    CHECK_EQ(int(closed), 300);
    CHECK(fine > 50 && fine < 300);
}

static void testTcp() {
    Socket listener(SOCK_STREAM);
    const u16 port = bindSomewhere(listener);
    listener.listen();
    std::unique_ptr<Socket> s;

    // Nothing happens before the player agrees.
    auto o = make(plain(R::Tcp, "127.0.0.1", port), "", false);
    CHECK(!waitFor([&] { return o->step() != Step::Asking || (s = listener.accept()); }, 200));
    o->refuse();
    CHECK(o->step() == Step::Closed);
    CHECK_EQ(o->problem(), "");
    o->allow(); // too late
    CHECK(o->step() == Step::Closed);
    CHECK(!waitFor([&] { return bool(s = listener.accept()); }, 200));

    o = make(plain(R::Tcp, "127.0.0.1", port));
    CHECK(waitFor([&] { return o->step() == Step::Open; }));
    CHECK(waitFor([&] { return bool(s = listener.accept()); }));
    CHECK(say(*o, "hi"));
    u8 b[4096];
    CHECK(waitFor([&] { return s->receive(b, sizeof b) == 2; }));
    s->send(reinterpret_cast<const u8*>("yes"), 3);
    CHECK_EQ(read(*o, 3), "yes");
    // More than fits at once, in both directions
    std::string sent, got;
    CHECK(waitFor([&] {
        for (int i = 0; i < 50 && sent.size() < 2000000; i++) {
            const std::string part(1000, char('a' + sent.size() / 1000 % 26));
            if (!say(*o, part)) break;
            sent += part;
        }
        o->step();
        for (int n; (n = s->receive(b, sizeof b)) > 0;) got.append(b, b + n);
        return got.size() == 2000000;
    }, 20000));
    CHECK(got == sent);
    s->send(reinterpret_cast<const u8*>("bye"), 3);
    s.reset();
    CHECK(waitFor([&] { return o->state() == Link::State::Closed; }));
    CHECK_EQ(read(*o), "bye"); // still there

    // The last words arrive.
    o = make(plain(R::Tcp, "127.0.0.1", port));
    CHECK(waitFor([&] { return o->step() == Step::Open && (s = listener.accept()); }));
    say(*o, "end");
    o->close();
    CHECK(waitFor([&] { return s->receive(b, sizeof b) == 3; }));
    CHECK(waitFor([&] { return s->receive(b, sizeof b) == 0; }));

    // Nobody there
    Socket quiet(SOCK_STREAM);
    o = make(plain(R::Tcp, "127.0.0.1", bindSomewhere(quiet)));
    CHECK(waitFor([&] { return o->step() == Step::Closed; }, 12000));
    CHECK_EQ(o->problem(), "127.0.0.1 does not answer");
    o = make(plain(R::Tcp, "a..b", 80)); // cannot be looked up, not even by asking around
    CHECK(waitFor([&] { return o->step() == Step::Closed; }));
    CHECK_EQ(o->problem(), "a..b was not found");
}

static void testDatagrams() {
    Socket other(SOCK_DGRAM), stranger(SOCK_DGRAM);
    const u16 port = bindSomewhere(other);
    bindSomewhere(stranger);
    auto o = make(plain(R::Udp, "127.0.0.1", port));
    CHECK(waitFor([&] { return o->step() == Step::Open; }));
    o->aim(kLocal, 9); // the player agreed to one server only
    say(*o, "ping");
    u8 b[100];
    u32 ip = 0;
    u16 from = 0;
    CHECK(waitFor([&] { return other.receiveFrom(b, sizeof b, ip, from) == 4; }));
    other.sendTo({'a', 'b', 'c'}, ip, from);
    other.sendTo({'d'}, ip, from);
    CHECK(waitFor([&] { return o->available() == 2; }));
    CHECK_EQ(o->receive(b, 2), 2u); // the "c" is lost
    CHECK_EQ(o->receive(b, 10), 1u);
    CHECK_EQ(int(b[0]), int('d'));
    CHECK_EQ(o->receive(b, 10), 0u);
    u32 address = 0, senderPort = 0;
    o->sender(address, senderPort);
    CHECK_EQ(address, kLocal);
    CHECK_EQ(senderPort, u32(port));
}

int main() {
    const std::pair<const char*, void (*)()> tests[] = {
        {"places", testPlaces}, {"requests", testRequests}, {"answers", testAnswers}, {"tcp", testTcp}, {"datagrams", testDatagrams},
    };
    return runTests(tests);
}
