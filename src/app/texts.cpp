#include "texts.h"

#include <algorithm>
#include <cstring>

namespace mpx {

using Clock = std::chrono::steady_clock;

static constexpr size_t kLongest = 2000; // phones split long ones, but not without end
static constexpr size_t kMost = 20;      // that wait to be read

std::string readable(const Bytes& b) {
    static const char hex[] = "0123456789ABCDEF";
    std::string s;
    for (size_t i = 0; i < b.size(); i++) {
        const u8 c = b[i];
        const bool edge = c == ' ' && (i == 0 || i + 1 == b.size()); // might get lost
        if (c == '\\') s += "\\\\";
        else if ((c >= ' ' && c < 127 && !edge) || c > 0xA0) appendUtf8(s, c);
        else s += "\\x", s += hex[c >> 4], s += hex[c & 15];
    }
    return s;
}

Bytes unreadable(const std::string& s) {
    std::vector<u32> in = decodeUtf8(s);
    auto space = [](u32 c) { return c <= ' ' || c == 0xFEFF || c == 0xA0; };
    while (!in.empty() && space(in.back())) in.pop_back();
    in.erase(in.begin(), std::find_if_not(in.begin(), in.end(), space));
    auto digit = [&](size_t i) {
        const u32 c = i < in.size() ? in[i] : 0;
        return c >= '0' && c <= '9' ? int(c - '0') : c >= 'A' && c <= 'F' ? int(c - 'A' + 10) : c >= 'a' && c <= 'f' ? int(c - 'a' + 10) : -1;
    };
    Bytes b;
    for (size_t i = 0; i < in.size(); i++) {
        if (in[i] == '\\' && i + 1 < in.size() && in[i + 1] == '\\') b.push_back('\\'), i++;
        else if (in[i] == '\\' && i + 1 < in.size() && in[i + 1] == 'x' && digit(i + 2) >= 0 && digit(i + 3) >= 0) b.push_back(u8(digit(i + 2) * 16 + digit(i + 3))), i += 3;
        else b.push_back(in[i] < 256 ? u8(in[i]) : u8('?'));
    }
    return b;
}

// What the player and the game share
struct Texts::Desk {
    mutable std::mutex lock;
    enum class Step { None, Asking, Sent, Failed } step = Step::None; // of the message to send
    std::string number;
    Bytes message;
    std::set<std::string> marks; // the game has looked for messages with these
    std::deque<Bytes> inbox;     // as they came, with the mark
    const Line* waiting = nullptr;
    Clock::time_point since;
    bool enough = false; // the player does not want to wait any longer
};

class Texts::Line final : public Link {
public:
    Line(std::shared_ptr<Desk> desk, std::string number, std::string mark, bool reads)
        : desk_(std::move(desk)), number_(std::move(number)), mark_(std::move(mark)) {
        std::lock_guard<std::mutex> g(desk_->lock);
        if (reads) desk_->marks.insert(mark_);
    }
    ~Line() override { close(); }

    State state() override {
        std::lock_guard<std::mutex> g(desk_->lock);
        if (desk_->waiting == this && desk_->enough) desk_->waiting = nullptr, closed_ = true;
        return closed_ ? State::Closed : State::Open;
    }
    size_t available() override {
        std::lock_guard<std::mutex> g(desk_->lock);
        const auto m = next();
        return m == desk_->inbox.end() ? 0 : std::max<size_t>(1, m->size() - mark_.size());
    }
    // One message for each call. What does not fit is lost.
    size_t receive(u8* to, size_t most) override {
        std::lock_guard<std::mutex> g(desk_->lock);
        const auto m = next();
        if (m == desk_->inbox.end()) {
            if (desk_->waiting != this) desk_->waiting = this, desk_->since = Clock::now(), desk_->enough = false;
            return 0;
        }
        desk_->waiting = nullptr;
        const size_t n = std::min(most, m->size() - mark_.size());
        if (n) std::memcpy(to, m->data() + mark_.size(), n);
        desk_->inbox.erase(m);
        return n;
    }
    bool send(const u8* from, size_t size) override {
        std::lock_guard<std::mutex> g(desk_->lock);
        refused_ = number_.empty() || size > kLongest;
        if (refused_) return true;
        if (desk_->step == Desk::Step::None) {
            desk_->number = number_;
            desk_->message.assign(mark_.begin(), mark_.end());
            desk_->message.insert(desk_->message.end(), from, from + size);
            desk_->step = Desk::Step::Asking;
            asks_ = true;
        }
        if (desk_->step == Desk::Step::Asking) return false;
        refused_ = desk_->step == Desk::Step::Failed;
        desk_->step = Desk::Step::None;
        asks_ = false;
        return true;
    }
    bool refused() override { return refused_; }
    void close() override {
        std::lock_guard<std::mutex> g(desk_->lock);
        if (desk_->waiting == this) desk_->waiting = nullptr;
        if (asks_) desk_->step = Desk::Step::None, asks_ = false;
        closed_ = true;
    }

private:
    std::deque<Bytes>::iterator next() {
        return std::find_if(desk_->inbox.begin(), desk_->inbox.end(),
                            [&](const Bytes& m) { return m.size() > mark_.size() && std::equal(mark_.begin(), mark_.end(), m.begin(), [](char a, u8 b) { return u8(a) == b; }); });
    }

    const std::shared_ptr<Desk> desk_;
    const std::string number_, mark_;
    bool closed_ = false, refused_ = false, asks_ = false;
};

Texts::Texts() : desk_(std::make_shared<Desk>()) {}
Texts::~Texts() = default;

std::shared_ptr<Link> Texts::open(const std::string& number, const std::string& mark, bool reads) { return std::make_shared<Line>(desk_, number, mark, reads); }

bool Texts::asking(Message& m) const {
    std::lock_guard<std::mutex> g(desk_->lock);
    if (desk_->step != Desk::Step::Asking) return false;
    auto shown = [](auto begin, auto end) {
        std::string s;
        for (auto i = begin; i != end; ++i) {
            const u8 c = u8(*i);
            if (c == '\n' || (c >= ' ' && c < 127) || c > 0xA0) appendUtf8(s, c);
            else if (c != '\r') s += '.';
        }
        return s;
    };
    m.number = shown(desk_->number.begin(), desk_->number.end());
    m.text = shown(desk_->message.begin(), desk_->message.end());
    m.copy = readable(desk_->message);
    return true;
}

void Texts::answer(bool sent) {
    std::lock_guard<std::mutex> g(desk_->lock);
    if (desk_->step == Desk::Step::Asking) desk_->step = sent ? Desk::Step::Sent : Desk::Step::Failed;
}

int Texts::hungry() const {
    std::lock_guard<std::mutex> g(desk_->lock);
    if (!desk_->waiting || desk_->enough) return 0;
    return std::max(1, int(std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - desk_->since).count()));
}

void Texts::stopWaiting() {
    std::lock_guard<std::mutex> g(desk_->lock);
    if (desk_->waiting) desk_->enough = true;
}

bool Texts::listens() const {
    std::lock_guard<std::mutex> g(desk_->lock);
    return !desk_->marks.empty();
}

bool Texts::give(const std::string& copied) {
    const Bytes m = unreadable(copied);
    std::lock_guard<std::mutex> g(desk_->lock);
    const bool fits = m.size() <= kLongest && std::any_of(desk_->marks.begin(), desk_->marks.end(), [&](const std::string& mark) {
        return m.size() > mark.size() && std::equal(mark.begin(), mark.end(), m.begin(), [](char a, u8 b) { return u8(a) == b; });
    });
    if (!fits || desk_->inbox.size() >= kMost) return false;
    desk_->inbox.push_back(m);
    desk_->waiting = nullptr; // until the game looks again and still finds nothing
    return true;
}

} // namespace mpx
