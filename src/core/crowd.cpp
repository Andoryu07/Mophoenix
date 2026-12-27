#include "crowd.h"

#include <algorithm>

namespace mpx {

static constexpr size_t kRoom = 1 << 16;

Crowd::Crowd(bool waits, Make make) : waits_(waits), make_(std::move(make)) {
    if (make_) door_ = make_(waits, nullptr);
    if (door_ && waits) door_->expectMore();
}

void Crowd::tell(s32 id, Sign sign) {
    news_.push_back({id, sign});
    if (news_.size() > 64) news_.pop_front(); // the game does not ask
    signs_ |= sign;
}

void Crowd::welcome() {
    s32 id = waits_ ? 1 : kHost;
    while (std::any_of(phones_.begin(), phones_.end(), [&](const Phone& p) { return p.id == id; })) id++;
    const std::shared_ptr<Link> link = std::move(door_);
    phones_.push_back({id, link, {}});
    met_ = true;
    tell(id, Joined);
    if (!waits_) return;
    door_ = make_(true, link.get());
    full_ = phones_.size() >= kMost;
    if (full_ && door_) door_->close(), door_ = nullptr;
}

void Crowd::flush(Phone& p) {
    if (!p.waiting.empty() && p.link->send(p.waiting.data(), p.waiting.size())) p.waiting.clear();
}

void Crowd::poll() {
    if (door_) {
        const State s = door_->state();
        if (s == State::Open) welcome();
        else if (s == State::Closed) door_ = nullptr;
    }
    for (size_t i = 0; i < phones_.size();) {
        Phone& p = phones_[i];
        const State s = p.link->state();
        flush(p);
        if (s != State::Closed || p.link->available()) { // the last words first
            i++;
            continue;
        }
        tell(p.id, Left);
        phones_.erase(phones_.begin() + ptrdiff_t(i));
    }
    if (full_ && phones_.size() < kMost && !phones_.empty()) {
        full_ = false;
        door_ = make_(true, phones_[0].link.get());
    }
    if (met_ && phones_.empty() && door_) door_->close(), door_ = nullptr;
}

Link::State Crowd::state() {
    poll();
    return !phones_.empty() ? State::Open : door_ ? State::Waiting : State::Closed;
}

size_t Crowd::available() {
    size_t n = 0;
    for (Phone& p : phones_) n += p.link->available();
    return n;
}

size_t Crowd::receive(u8* to, size_t most) {
    for (size_t i = 0; i < phones_.size(); i++) {
        Phone& p = phones_[(turn_ + i) % phones_.size()];
        const size_t n = p.link->receive(to, most);
        if (!n) continue;
        from_ = p.id;
        turn_ = (turn_ + i + 1) % phones_.size(); // everybody gets a turn
        return n;
    }
    return 0;
}

bool Crowd::send(const u8* from, size_t size) {
    // All or nobody, so that nothing arrives twice after another try
    for (Phone& p : phones_)
        if ((to_ == kEverybody || to_ == p.id) && !p.waiting.empty() && p.waiting.size() + size > kRoom) return false;
    for (Phone& p : phones_)
        if (to_ == kEverybody || to_ == p.id) p.waiting.insert(p.waiting.end(), from, from + size), flush(p);
    return true;
}

bool Crowd::writable() {
    return std::all_of(phones_.begin(), phones_.end(), [](const Phone& p) { return p.waiting.empty() && p.link->writable(); });
}

void Crowd::close() {
    if (door_) door_->close(), door_ = nullptr;
    for (Phone& p : phones_) flush(p), p.link->close();
    phones_.clear();
    met_ = true, full_ = false;
}

u32 Crowd::signs() {
    const u32 s = signs_;
    signs_ = 0;
    return s;
}

bool Crowd::news(s32& id, u32& sign) {
    if (news_.empty()) return false;
    id = news_.front().id, sign = news_.front().sign;
    news_.pop_front();
    if (news_.empty()) signs_ = 0;
    return true;
}

bool Crowd::aim(s32 id) {
    if (!waits_) id = kHost; // guests hear only the host, and only it hears them
    to_ = id;
    return id == kEverybody || std::any_of(phones_.begin(), phones_.end(), [&](const Phone& p) { return p.id == id; });
}

void Crowd::dismiss(s32 id) {
    for (Phone& p : phones_)
        if (p.id == id) flush(p), p.link->close();
}

} // namespace mpx
