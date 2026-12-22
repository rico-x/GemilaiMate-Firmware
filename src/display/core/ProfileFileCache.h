#ifndef PROFILEFILECACHE_H
#define PROFILEFILECACHE_H

#include <cstddef>
#include <cstdlib>
#include <cstring>

// Text of the profile files as last read, kept in PSRAM. The web UI asks for all profiles at once, and reading them from
// flash took the web server's task half a second for 8 profiles: no other request was served meanwhile.
// Not thread-safe, the owner locks. Files past the limit are not kept and get read every time.
class ProfileFileCache {
  public:
    using Alloc = void *(*)(size_t);
    static constexpr size_t MAX_BYTES = 256 * 1024;

    struct Entry {
        Entry *next;
        size_t bytes; // of the whole block: this header, the id with its NUL, the text
        size_t size;  // of the text, which has no NUL
        const char *id() const { return reinterpret_cast<const char *>(this + 1); }
        const char *text() const { return id() + std::strlen(id()) + 1; }
    };

    // alloc: ps_malloc on the device; the memory is released with free().
    explicit ProfileFileCache(Alloc alloc, size_t maxBytes = MAX_BYTES) : _alloc(alloc), _maxBytes(maxBytes) {}
    ~ProfileFileCache() {
        while (_first != nullptr)
            erase(_first->id());
    }
    ProfileFileCache(const ProfileFileCache &) = delete;
    ProfileFileCache &operator=(const ProfileFileCache &) = delete;

    // Valid until the next put() or erase().
    const Entry *find(const char *id) const {
        const Entry *entry = _first;
        while (entry != nullptr && std::strcmp(entry->id(), id) != 0)
            entry = entry->next;
        return entry;
    }

    // Replaces an earlier text of the same file. False when it does not fit; then nothing is kept for this id.
    bool put(const char *id, const char *text, size_t size) {
        erase(id);
        const size_t idSize = std::strlen(id) + 1;
        const size_t bytes = sizeof(Entry) + idSize + size;
        if (bytes > _maxBytes - _bytes)
            return false;
        auto *entry = static_cast<Entry *>(_alloc(bytes));
        if (entry == nullptr)
            return false;
        entry->next = _first;
        entry->bytes = bytes;
        entry->size = size;
        char *data = reinterpret_cast<char *>(entry + 1);
        std::memcpy(data, id, idSize);
        std::memcpy(data + idSize, text, size);
        _first = entry;
        _bytes += bytes;
        return true;
    }

    void erase(const char *id) {
        for (Entry **link = &_first; *link != nullptr; link = &(*link)->next) {
            if (std::strcmp((*link)->id(), id) != 0)
                continue;
            Entry *entry = *link;
            *link = entry->next;
            _bytes -= entry->bytes;
            std::free(entry);
            return;
        }
    }

    size_t bytes() const { return _bytes; }

  private:
    Alloc _alloc;
    size_t _maxBytes;
    size_t _bytes = 0;
    Entry *_first = nullptr;
};

#endif // PROFILEFILECACHE_H
