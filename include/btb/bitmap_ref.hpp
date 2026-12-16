#pragma once
// A loaded original bitmap. The original game registered each bitmap once in
// its bitmap table (00403770, by filename, up to 800 entries) and drew by the
// surface it got back. BitmapRef is that handle: BitmapRef::load registers
// the filename once and every draw afterwards carries only the small id, so
// nothing on the frame path looks a bitmap up by name. Renderers keep their
// texture or surface for a bitmap in a table indexed by id().
#include <cstddef>
#include <cstdint>
#include <deque>
#include <mutex>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace btb::full_game {

class BitmapRef {
public:
    BitmapRef() = default;
    // Register an original filename (case-insensitive, either separator).
    // The same file always gets the same id. Call it where the game loads
    // the bitmap, not per frame.
    static BitmapRef load(std::string_view original_name) {
        auto& r = registry();
        std::string key;
        key.reserve(original_name.size());
        for (char c : original_name) {
            if (c == '\\') c = '/';
            if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
            key.push_back(c);
        }
        std::lock_guard lock(r.mutex);
        if (const auto it = r.ids.find(key); it != r.ids.end()) return BitmapRef(it->second);
        r.names.emplace_back(original_name);
        const auto id = static_cast<std::uint32_t>(r.names.size());
        r.ids.emplace(std::move(key), id);
        return BitmapRef(id);
    }
    // Ids run from 1 to count(); 0 is "no bitmap".
    [[nodiscard]] static std::uint32_t count() {
        auto& r = registry();
        std::lock_guard lock(r.mutex);
        return static_cast<std::uint32_t>(r.names.size());
    }

    [[nodiscard]] std::uint32_t id() const noexcept { return id_; }
    explicit operator bool() const noexcept { return id_ != 0; }
    // The filename as the game first registered it (diagnostics, traces).
    [[nodiscard]] const std::string& name() const {
        static const std::string none;
        if (!id_) return none;
        auto& r = registry();
        std::lock_guard lock(r.mutex);
        return r.names[id_ - 1];  // deque: references stay valid as it grows
    }
    friend bool operator==(BitmapRef, BitmapRef) = default;

private:
    explicit BitmapRef(std::uint32_t id) noexcept : id_(id) {}
    struct Registry {
        std::mutex mutex;
        std::deque<std::string> names;
        std::unordered_map<std::string, std::uint32_t> ids;
    };
    static Registry& registry() {
        static Registry r;
        return r;
    }
    std::uint32_t id_{};
};

// An activity's own bitmap table: (surface kind, index) -> BitmapRef, as the
// original kept its loaded surfaces in globals. Each entry is registered the
// first time it is used; afterwards a draw costs two array indexings.
class BitmapTable {
public:
    template <class Name>
    BitmapRef get(std::size_t kind, std::size_t index, Name&& name) {
        if (refs_.size() <= kind) refs_.resize(kind + 1);
        auto& row = refs_[kind];
        if (row.size() <= index) row.resize(index + 1);
        if (!row[index]) row[index] = BitmapRef::load(name());
        return row[index];
    }
    void clear() noexcept { refs_.clear(); }

private:
    std::vector<std::vector<BitmapRef>> refs_;
};

// A filename that lives in a constexpr catalog (static storage for the whole
// run, e.g. park_designer_retail_catalog.hpp). The catalog stays the original
// data; its entries are registered on first use and found again by the
// address of the name, never by comparing text. Only pass views of
// static-storage names: a temporary string's address can be reused.
[[nodiscard]] inline BitmapRef catalog_bitmap(std::string_view static_name) {
    struct Key {
        const char* data;
        std::size_t size;
        bool operator==(const Key&) const = default;
    };
    struct Hash {
        std::size_t operator()(const Key& k) const noexcept {
            return std::hash<const void*>{}(k.data) ^ (k.size * 0x9E3779B97F4A7C15ull);
        }
    };
    thread_local std::unordered_map<Key, BitmapRef, Hash> refs;
    auto& ref = refs[Key{static_name.data(), static_name.size()}];
    if (!ref) ref = BitmapRef::load(static_name);
    return ref;
}

// bitmap<"Data/ui/printbar.bmp">(): a fixed original filename, registered the
// first time this line runs and an id copy every time after.
template <std::size_t N>
struct BitmapName {
    char text[N]{};
    constexpr BitmapName(const char (&value)[N]) {
        for (std::size_t i = 0; i < N; ++i) text[i] = value[i];
    }
};
template <BitmapName Name>
[[nodiscard]] BitmapRef bitmap() {
    static const BitmapRef ref = BitmapRef::load(Name.text);
    return ref;
}

}  // namespace btb::full_game
