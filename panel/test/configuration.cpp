#define NOMINMAX
#include "../Configuration.hpp"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <functional>
#include <thread>

using namespace panel::config;
using namespace std::chrono;
#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #expr); \
    std::exit(1); } } while (false)

namespace {
const File a{MHWI_HEAD, "pl/f_equip/a/helm/mod/same.mod3"};
const File b{MHWI_HEAD, "pl/f_equip/b/helm/mod/same.mod3"};
const File body{MHWI_BODY, "pl/m_equip/c/body/mod/model.mod3"};
const Key left{0, "眨眼"}, right{2, "眨眼"}, missingKey{5, "missing"}, other{0, "Other"};
const Equipment sample{{{left, .23456789f}, {right, 0.f}, {missingKey, .9f}},
    {{left, Rule::BlinkLeft}, {right, Rule::BlinkRight}, {other, Rule::LipOpen}}, true};
// Pass fixed responses as function pointers so MSVC tests the runtime branch (/W4 C4127).
constexpr auto ok = +[] { return Error::None; };

fs::path path(const Files& files, const File& file) {
    return files.game / "nativePC" / (file == preferences ? fs::path("plugins/MHWI-BlendShape-Panel.json")
        : fs::path(file.model).replace_extension(".json"));
}
void put(const fs::path& where, const std::string& bytes) {
    fs::create_directories(where.parent_path());
    CHECK(std::ofstream(where, std::ios::binary) << bytes);
}
std::string get(const fs::path& where) {
    std::ifstream in(where, std::ios::binary);
    CHECK(in);
    return {std::istreambuf_iterator<char>(in), {}};
}
std::string serialized(const File& file, const Equipment& data) {
    std::string bytes;
    CHECK(encode(file, {data}, bytes) == Error::None);
    return bytes;
}

struct Disk : Files {
    unsigned reads{}, writes{};
    unsigned slowMs{};
    std::function<void()> reading;
    explicit Disk(fs::path dir) : Files{std::move(dir)} { fs::create_directories(game); }
    Error load(const File& file, Document& result) {
        ++reads;
        if (reading) reading();
        if (slowMs) std::this_thread::sleep_for(milliseconds(slowMs));
        return Files::load(file, result);
    }
    Error save(const File& file, const Bytes& original, const std::string& bytes) {
        ++writes;
        return Files::save(file, original, bytes);
    }
};

struct Consumer {
    std::vector<std::string> events;
    std::set<Key> available{left, right, other};
    std::map<File, std::map<Key, Rule>> active;
    std::map<File, bool> hidden;
    std::vector<std::map<Key, float>> batches;
    uint64_t target{};
    unsigned enumerations{}, releases{}, visibilityCalls{};
    Error reject{};
    bool queryFailed{};

    void begin(const std::optional<MHWI_CharacterSnapshot>& snapshot) {
        target = snapshot ? snapshot->target_id : 0;
    }
    void release(const Identity& id) {
        ++releases;
        events.push_back("release");
        active.erase(id.file);
        hidden.erase(id.file);
    }
    void visibility(const Identity& id, bool hide) {
        CHECK(target == id.target);
        ++visibilityCalls;
        hidden[id.file] = hide;
    }
    Directory resolve(const Identity& id, const Equipment& data) {
        CHECK(target == id.target);
        if (data.manual.empty() && data.bindings.empty()) return {};
        ++enumerations;
        Directory keys;
        if (queryFailed) {
            for (const auto& item : data.manual) keys.uncertain.insert(item.first.first);
        } else keys.available = available;
        return keys;
    }
    Error baseline(const Identity& id, uint32_t mesh, const std::map<Key, float>& group) {
        CHECK(target == id.target && !group.empty());
        for (const auto& item : group) CHECK(item.first.first == mesh);
        batches.push_back(group);
        events.push_back("manual");
        return mesh == 0 ? reject : Error::None;
    }
    void authorize(const Identity& id, const std::map<Key, Rule>& rules) {
        CHECK(target == id.target);
        events.push_back("authorize");
        active[id.file] = rules;
    }
};

struct Client {
    Disk disk;
    Configuration config;
    Consumer consumer;
    MHWI_CharacterSnapshot live{1, 0x100};
    bool failure{};
    unsigned wakes{}, snapshots{}, rechecks{};
    explicit Client(fs::path dir) : disk(std::move(dir)) {}
    void wear(const File& file, uint64_t wearId, uint64_t handle, uint32_t meshes = 3) {
        live.wear[file.part] = wearId;
        auto& info = live.equipment[file.part];
        info = {handle, meshes};
        CHECK(!strcpy_s(info.model_path, file.model.c_str()));
    }
    void tick(Tick now = 0) {
        ++wakes;
        bool first = true;
        config.discover(disk, now, [&](auto* out) {
            ++snapshots;
            if (!first) ++rechecks;
            first = false;
            if (failure) return false;
            *out = live;
            return true;
        }, [&](const auto& id) { consumer.release(id); });
        config.apply(consumer, now);
    }
    const Slot& head() const {
        const auto* slot = config.current(MHWI_HEAD);
        CHECK(slot);
        return *slot;
    }
    Error edit(Equipment data) {
        return config.edit(head().id, std::move(data), ok);
    }
    void flush(Tick now = 0) { config.flush(disk, now); }
};

void pathsAndFormat(const fs::path& root) {
    Client c(root);
    c.wear(a, 1, 2, 0);
    c.tick();
    CHECK(c.head().ready() && !fs::exists(root / "nativePC"));
    CHECK(c.edit({{}, {}, true}) == Error::None);
    c.config.saveAll();
    c.flush();
    CHECK(fs::exists(path(c.disk, a)) && !fs::exists(root / "nativePC" / a.model));
    c.wear(b, 2, 3, 1);
    c.consumer.available.clear();
    c.tick();
    CHECK(!c.head().value.equipment.hideFaceHair && !fs::exists(path(c.disk, b).parent_path()));
    CHECK(c.edit(sample) == Error::None);
    c.config.saveAll();
    c.flush();
    Document got;
    CHECK(c.disk.load(a, got) == Error::None && got.equipment.hideFaceHair && got.equipment.manual.empty());
    CHECK(c.disk.load(b, got) == Error::None && got.equipment == sample);
    for (auto model : {"C:/x.mod3", "/pl/f_equip/a/helm/mod/x.mod3", "pl/f_equip/../helm/mod/x.mod3",
                       "pl/f_equip//helm/mod/x.mod3", "pl/f_equip/a/helm/mod/con.mod3",
                       "pl/f_equip/nul/helm/mod/x.mod3", "pl/f_equip/a/body/mod/x.mod3",
                       "pl/f_equip/a/helm/mod/X.mod3", "pl/f_equip/a/helm/mod/x.json",
                       "pl/f_equip/a/helm/mod/x:ads.mod3", "pl/f_equip/a/helm/mod/x\\y.mod3"})
        CHECK(c.disk.load({MHWI_HEAD, model}, got) == Error::Path);
    for (const File file : {File{MHWI_ARMS, "pl/m_equip/a/arm/mod/y.mod3"},
                            File{MHWI_WAIST, "pl/f_equip/a/wst/mod/z.mod3"},
                            File{MHWI_LEGS, "pl/m_equip/b/leg/mod/l.mod3"}, body})
        CHECK(c.disk.load(file, got) == Error::None && !got.original);
    CHECK(CreateHardLinkW((root / "alias").c_str(), path(c.disk, a).c_str(), nullptr));
    CHECK(c.disk.load(a, got) == Error::Path);
    CHECK(c.disk.save(a, {}, serialized(a, sample)) == Error::Path);
    std::puts("PASS T01 packed, zero meshes/keys, five slots, same basename in a and b, no discovery writes, invalid paths and hardlink");
    const auto bytes = get(path(c.disk, b));
    CHECK(bytes == serialized(b, sample));
    CHECK(decode(b, bytes, got) == Error::None && got.equipment == sample);
    CHECK(!got.equipment.manual.contains(other) && got.equipment.manual.at(right) == 0.f);
    CHECK(c.config.unsaved().empty());
    std::printf("PASS T02 exact roundtrip %s\n", bytes.c_str());
}

void invalidFiles(const fs::path& root) {
    const auto good = serialized(a, sample);
    auto mutate = [&](std::string from, std::string to) {
        auto bytes = good;
        CHECK(bytes.find(from) != std::string::npos);
        return bytes.replace(bytes.find(from), from.size(), to);
    };
    const auto duplicate = [&](std::string array) {
        const auto pos = good.find('[', good.find(array)) + 1;
        return std::string(good).insert(pos, good.substr(pos, good.find('}', pos) - pos + 1) + ",");
    };
    std::vector<std::string> bad{
        "", "{", good + "{}", good + '\0', good.substr(0, good.size() - 1),
        mutate("\"format\":\"MHWI-BlendShape.Equipment\",", ""), mutate("Equipment", "Other"),
        mutate(a.model, b.model), mutate("\"version\":1", "\"version\":2"),
        mutate("\"version\":1", "\"version\":1.0"), mutate("{", "{\"extra\":true,"),
        mutate("{", "{\"vers\\u0069on\":1,"), mutate("\"mesh\":0", "\"mesh\":0,\"mesh\":1"),
        duplicate("manual"), duplicate("bindings"), mutate("BlinkLeft", "JawOpen"),
        mutate("\"mesh\":0", "\"mesh\":-1"), mutate("\"mesh\":0", "\"mesh\":4294967295"),
        mutate("\"mesh\":0", "\"mesh\":1.2"), mutate("true", "1"), mutate("Other", ""),
        mutate("Other", "a\\u0000b"), mutate("Other", "\xff"), mutate("Other", "眨眼"),
        mutate("\"weight\":0.0", "\"weight\":false"), mutate("\"weight\":0.0", "\"weight\":1e999"),
        mutate("\"weight\":0.0", "\"weight\":1.01"), mutate("\"weight\":0.0", "\"weight\":-0.1"),
        mutate("\"rule\"", "\"peak\""), "[[[[[[[[[]]]]]]]]]", std::string(maxBytes + 1, ' ')};
    Client c(root);
    put(path(c.disk, body), serialized(body, sample));
    c.wear(body, 9, 11);
    unsigned index = 20;
    for (const auto& bytes : bad) {
        put(path(c.disk, a), bytes);
        c.wear(a, index, index);
        ++index;
        c.tick();
        CHECK(!c.head().ready() && !c.config.diagnostic().empty() && c.config.current(MHWI_BODY)->ready());
        CHECK(c.edit({}) == Error::Unavailable && c.config.unsaved().empty());
        CHECK(get(path(c.disk, a)) == bytes);
    }
    c.wear(b, 5, 6);
    c.tick();
    unsigned calls = 0;
    auto edit = [&](const Equipment& value) {
        return c.config.edit(c.head().id, value, [&] { ++calls; return Error::None; });
    };
    Equipment many;
    for (unsigned i = 0; i < maxEntries; ++i) many.manual[{0, std::to_string(i)}] = .5f;
    const auto size = serialized(b, many).size();
    CHECK(edit(many) == Error::None);
    many.bindings[left] = Rule::BlinkLeft;
    CHECK(edit(many) == Error::Limit && calls == 1);
    c.config.saveAll();
    c.flush();
    Document loaded;
    CHECK(c.disk.load(b, loaded) == Error::None && loaded.equipment.manual.size() == maxEntries);
    const auto bytes = get(path(c.disk, b));
    CHECK(decode(b, std::string(bytes).insert(bytes.find('[') + 1,
        "{\"key\":\"x\",\"mesh\":0,\"rule\":\"LipOpen\"}"), loaded) == Error::Limit);
    c.wear({MHWI_HEAD, "pl/f_equip/limit/helm/mod/x.mod3"}, 7, 8);
    c.tick();
    const auto file = c.head().id.file;
    const auto overhead = serialized(file, {{{{1, "z"}, 1.f}}}).size() - 1;
    std::string name(maxBytes - overhead, 'z');
    CHECK(edit({{{{1, name + "z"}, 1.f}}}) == Error::Limit);
    CHECK(edit({{{{1, std::string(maxBytes / 2, '"')}, 1.f}}}) == Error::Limit);
    CHECK(edit({{{left, NAN}}}) == Error::Invalid);
    CHECK(edit({{}, {{left, Rule::JawOpen}}}) == Error::Invalid);
    CHECK(edit({{{{0, "\xff"}, 1.f}}}) == Error::Invalid && calls == 1);
    CHECK(edit({{{{1, name}, 1.f}}}) == Error::None && calls == 2);
    c.config.saveAll();
    c.flush();
    CHECK(c.disk.load(file, loaded) == Error::None && loaded.original->size() == maxBytes);
    std::printf("PASS T03 %zu malformed files isolated, 8192 entries=%zu bytes, 1 MiB exact, oversized/escaped edits rejected before execution\n", bad.size(), size);
}

void capacity(const fs::path& root) {
    Client c(root);
    put(path(c.disk, a), serialized(a, sample));
    c.wear(a, 1, 1);
    c.tick();
    const auto before = get(path(c.disk, a));
    auto change = sample;
    change.hideFaceHair = false;
    CHECK(c.config.edit(c.head().id, change, +[] { return Error::Rejected; }) == Error::Rejected);
    CHECK(c.config.unsaved().empty() && c.head().value.equipment == sample);
    for (unsigned i = 0; i < maxPending; ++i) {
        c.wear({MHWI_HEAD, "pl/f_equip/" + std::to_string(i) + "/helm/mod/x.mod3"}, i + 3, i + 4);
        c.tick();
        CHECK(c.edit(sample) == Error::None && c.config.dirtyCount() == 1);
    }
    const auto previous = c.config.unsaved().at(c.head().id.file);
    CHECK(c.config.edit(c.head().id, change, +[] { return Error::Stale; }) == Error::Stale);
    CHECK(c.config.unsaved().at(c.head().id.file).version == previous.version);
    auto merged = sample;
    merged.manual[left] = merged.manual[right] = .75f;
    CHECK(c.edit(merged) == Error::None);
    const auto& updated = c.config.unsaved().at(c.head().id.file);
    CHECK(updated.version > previous.version && updated.write.due == never);
    CHECK(updated.bytes == serialized(c.head().id.file, merged) && c.config.dirtyCount() == 1);
    c.wear(a, 55, 56);
    c.tick();
    CHECK(!c.config.dirtyCount() && c.head().value.equipment == sample);
    CHECK(c.edit(change) == Error::None);
    CHECK(c.config.setAutomatic(false, 1, ok) == Error::None);
    c.config.discardAll();
    c.flush(1);
    CHECK(!c.config.automatic() && c.disk.writes == 1 && c.config.unsaved().empty());
    CHECK(c.head().value.equipment == sample && get(path(c.disk, a)) == before);
    std::puts("PASS T04 swaps retire old drafts, failed and stale edits isolated, discard preserves preference");
}

BOOL WINAPI createCompetitor(LPCWSTR from, LPCWSTR to, DWORD flags) {
    CHECK(!(flags & MOVEFILE_REPLACE_EXISTING));
    put(to, "other");
    return MoveFileExW(from, to, flags);
}

void conflicts(const fs::path& root) {
    Client c(root);
    c.wear(a, 1, 1);
    c.tick();
    CHECK(c.edit(sample) == Error::None);
    c.config.saveAll();
    const auto first = c.config.unsaved().at(a);
    auto second = sample;
    second.hideFaceHair = false;
    CHECK(c.edit(second) == Error::None);
    c.flush(3);
    CHECK(get(path(c.disk, a)) == first.bytes && c.head().value.original == first.bytes);
    c.config.acknowledge(a, first.version, Error::Io, 4);
    CHECK(c.config.unsaved().at(a).write.error == Error::None);
    CHECK(c.config.unsaved().at(a).version > first.version);
    c.wear(b, 2, 2);
    c.tick();
    CHECK(c.config.unsaved().empty());
    c.wear(a, 3, 3);
    c.tick();
    CHECK(c.head().id.wear == 3 && c.head().value.equipment == sample);
    CHECK(c.edit(second) == Error::None);
    const auto file = path(c.disk, a);
    CHECK(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_READONLY));
    c.config.saveAll();
    for (Tick time : {0, 500, 1000, 3000, 7000, 20000}) c.flush(time);
    CHECK(c.disk.writes == 5 && c.config.unsaved().at(a).write.due == never);
    CHECK(get(file) == first.bytes && !c.config.diagnostic().empty());
    CHECK(SetFileAttributesW(file.c_str(), FILE_ATTRIBUTE_NORMAL));
    c.config.saveAll();
    c.flush();
    CHECK(c.config.unsaved().empty() && get(file) == serialized(a, second));
    CHECK(c.edit(sample) == Error::None);
    c.config.acknowledge(a, first.version, Error::None, 8);
    CHECK(c.head().value.original == serialized(a, second));
    put(file, "external");
    c.config.saveAll();
    c.flush();
    CHECK(c.config.unsaved().at(a).write.error == Error::Conflict && get(file) == "external");
    c.wear(b, 4, 4);
    c.tick();
    CHECK(c.edit(sample) == Error::None);
    c.disk.publish = createCompetitor;
    c.config.saveAll();
    c.flush();
    CHECK(get(path(c.disk, b)) == "other" && c.config.unsaved().at(b).write.error == Error::Conflict);
    for (const auto& entry : fs::recursive_directory_iterator(root)) CHECK(entry.path().extension() != ".tmp");
    Client late(root / "late");
    late.wear(a, 1, 1);
    late.tick();
    late.wear(b, 2, 2);
    put(path(late.disk, b), serialized(b, sample));
    late.disk.reading = [&] { late.wear(a, 3, 3); };
    late.tick();
    CHECK(late.head().id.wear == 3 && !late.head().ready() && late.config.delay(0, false) == 0);
    late.disk.reading = {};
    late.tick();
    CHECK(late.head().ready() && late.head().value.equipment == Equipment{});
    // Disk X -> Y -> X. A repeated receipt for the first Y must not legitimize an external Y.
    Client repeat(root / "repeat");
    const auto target = path(repeat.disk, a);
    put(target, serialized(a, sample));
    repeat.wear(a, 1, 1);
    repeat.tick();
    CHECK(repeat.edit(second) == Error::None);
    const auto old = repeat.config.unsaved().at(a);
    repeat.config.saveAll();
    repeat.flush();
    CHECK(repeat.edit(sample) == Error::None);
    repeat.config.saveAll();
    repeat.flush();
    CHECK(repeat.config.unsaved().empty() && get(target) == serialized(a, sample));
    auto latest = sample;
    latest.manual[left] = .5f;
    CHECK(repeat.edit(latest) == Error::None);
    repeat.config.acknowledge(a, old.version, Error::None, 9);
    CHECK(repeat.head().value.original == serialized(a, sample));
    put(target, old.bytes);
    repeat.config.saveAll();
    repeat.flush();
    CHECK(get(target) == old.bytes && repeat.config.unsaved().at(a).write.error == Error::Conflict);
    CHECK(repeat.config.unsaved().at(a).bytes == serialized(a, latest));
    std::puts("PASS T05 repeated receipt after content roundtrip preserves external file and pending edit");
    std::puts("PASS T05 A-B-A, old receipts, read-only replacement + 3 retries, manual retry, external change, first-create race, late read discarded");
}

void manualSave(const fs::path& root) {
    Client c(root);
    c.wear(a, 1, 1);
    c.tick();
    CHECK(c.edit(sample) == Error::None);
    c.flush(60000);
    CHECK(!c.disk.writes && c.config.delay(60000, false) == idleMs);
    c.wear(b, 2, 2);
    c.tick();
    CHECK(c.edit(sample) == Error::None);
    CHECK(c.config.setAutomatic(false, 1, ok) == Error::None);
    c.flush(60001);
    CHECK(c.disk.writes == 1 && c.config.dirtyCount() == 1);
    ++c.live.target_id;
    c.tick();
    CHECK(!c.config.dirtyCount() && c.head().value.equipment == Equipment{});
    c.wear(a, 3, 3);
    c.wear(body, 4, 4);
    c.tick();
    CHECK(c.head().value.equipment == Equipment{} && !fs::exists(path(c.disk, a)));
    CHECK(c.edit(sample) == Error::None);
    CHECK(c.config.edit(c.config.current(body.part)->id, sample, ok) == Error::None);
    Client restart(root);
    restart.wear(a, 1, 1);
    restart.tick();
    CHECK(!restart.config.automatic() && restart.head().value.equipment == Equipment{});

    c.config.saveAll();
    auto next = sample;
    next.manual[left] = .75f;
    next.bindings.clear();
    next.hideFaceHair = false;
    CHECK(c.edit(next) == Error::None);
    put(path(c.disk, body), "external");
    c.flush();
    CHECK(get(path(c.disk, a)) == serialized(a, sample) && get(path(c.disk, body)) == "external");
    CHECK(c.head().value.equipment == next && c.config.dirtyCount() == 2);
    CHECK(c.config.unsaved().at(body).write.error == Error::Conflict);
    c.flush(100000);
    CHECK(c.disk.writes == 3);
    c.config.discardAll();
    c.tick();
    CHECK(c.config.unsaved().empty() && c.head().value.equipment == sample);
    CHECK(c.config.current(body.part)->value.equipment == Equipment{} && get(path(c.disk, body)) == "external");
    fs::remove(path(c.disk, body));
    CHECK(c.config.edit(c.config.current(body.part)->id, sample, ok) == Error::None);
    CHECK(c.edit(next) == Error::None);
    c.config.saveAll();
    c.flush();
    CHECK(c.config.unsaved().empty() && get(path(c.disk, body)) == serialized(body, sample));

    CHECK(SetFileAttributesW(path(c.disk, a).c_str(), FILE_ATTRIBUTE_READONLY));
    CHECK(c.edit(sample) == Error::None);
    c.config.saveAll();
    c.flush();
    CHECK(c.config.unsaved().at(a).write.error == Error::Io);
    next.manual[left] = .25f;
    CHECK(c.edit(next) == Error::None);
    CHECK(SetFileAttributesW(path(c.disk, a).c_str(), FILE_ATTRIBUTE_NORMAL));
    c.flush(1000);
    c.flush(100000);
    CHECK(c.config.dirtyCount() == 1 && get(path(c.disk, a)) == serialized(a, sample));
    CHECK(c.head().value.equipment == next && c.head().value.original == serialized(a, sample));
    c.consumer.batches.clear();
    c.config.discardAll();
    c.tick();
    CHECK(c.head().value.equipment == sample && c.consumer.batches.size() == 1);
    CHECK(c.consumer.batches[0].size() == 1 && c.consumer.batches[0].at(left) == sample.manual.at(left));
    CHECK(SetFileAttributesW(path(c.disk, a).c_str(), FILE_ATTRIBUTE_READONLY));
    CHECK(c.edit(next) == Error::None);
    c.config.saveAll();
    c.flush();
    CHECK(c.config.unsaved().at(a).write.error == Error::Io);
    CHECK(SetFileAttributesW(path(c.disk, a).c_str(), FILE_ATTRIBUTE_NORMAL));
    const auto attempts = c.disk.writes;
    c.config.flush(c.disk, 60000, true);
    c.config.discardAll();
    c.flush(60000);
    CHECK(c.disk.writes == attempts && !c.config.dirtyCount());
    Client fresh(root);
    fresh.wear(a, 1, 1);
    fresh.tick();
    CHECK(fresh.head().value.equipment == sample);
    std::puts("PASS Feat-001 discard after partial save, only edited key, exact version on retry, cancelled retry, restart");
}

void preferencesTest(const fs::path& root) {
    {
        Client c(root);
        c.wear(a, 1, 1);
        c.tick();
        CHECK(c.config.automatic() && !fs::exists(path(c.disk, preferences)));
        CHECK(c.config.setAutomatic(false, 5, ok) == Error::None);
        c.flush(5);
        c.wear(b, 2, 2);
        c.tick();
        ++c.live.target_id;
        c.tick();
        CHECK(!c.config.automatic() && c.config.unsaved().empty());
    }
    Client c(root);
    put(path(c.disk, a), serialized(a, sample));
    c.wear(a, 3, 3);
    c.tick();
    CHECK(!c.config.automatic() && c.consumer.active[a].empty());
    CHECK(c.consumer.hidden.at(a) && c.consumer.batches.size() == 2);
    CHECK(c.config.setAutomatic(true, 6, ok) == Error::None);
    c.flush(6);
    c.tick(6);
    CHECK(c.config.automatic() && c.consumer.active.at(a).size() == 3);
    c.consumer.queryFailed = true;
    CHECK(c.config.setAutomatic(false, 7, ok) == Error::None);
    c.tick(7);
    CHECK(c.consumer.active.at(a).empty() && c.consumer.hidden.at(a));
    CHECK(c.config.setAutomatic(true, 8, ok) == Error::None);
    c.flush(8);
    const auto file = path(c.disk, preferences);
    const auto bytes = get(file);
    Client blocked(root);
    blocked.wear(a, 4, 4);
    auto lock = CreateFileW(file.c_str(), GENERIC_READ, 0, nullptr, OPEN_EXISTING, 0, nullptr);
    CHECK(lock != INVALID_HANDLE_VALUE);
    blocked.tick();
    CHECK(!blocked.config.automatic() && blocked.config.preferenceError() == Error::Io);
    CHECK(blocked.consumer.active[a].empty() && blocked.consumer.hidden[a] && !blocked.config.diagnostic().empty());
    CHECK(CloseHandle(lock));
    blocked.tick(999);
    CHECK(!blocked.config.automatic() && get(file) == bytes);
    blocked.tick(1000);
    CHECK(blocked.config.automatic() && blocked.consumer.active[a].size() == 3);
    for (auto bad : {"", "{", "{\"automatic\":true}", "{\"format\":\"MHWI-BlendShape.Preferences\",\"version\":1,\"automatic\":1}"}) {
        put(file, bad);
        Client invalid(root);
        invalid.wear(a, 1, 1);
        invalid.tick();
        CHECK(!invalid.config.automatic() && invalid.config.preferenceError() == Error::Invalid);
        CHECK(invalid.config.setAutomatic(true, 0, ok) == Error::Unavailable);
        invalid.flush();
        CHECK(get(file) == bad && !invalid.disk.writes && !invalid.config.diagnostic().empty());
    }
    std::puts("PASS T06 default, disable, equip/load/restart, manual + visibility, explicit enable, locked and malformed preferences fail closed");
}

void discovery(const fs::path& root) {
    panel::EquipmentApi api;
    CHECK(!api.connect(nullptr) && !api.at && reconnectMs == 1000);
    CHECK(!api.connect(GetModuleHandleW(nullptr)) && !api.write);
    Client c(root);
    c.tick();
    CHECK(c.config.snapshot() && c.config.diagnostic().empty() && c.disk.reads == 1);
    CHECK(c.config.delay(0, false) == 250 && c.config.delay(0, true) == 8);
    put(path(c.disk, a), serialized(a, sample));
    c.wear(a, 1, 1);
    c.tick();
    const auto id = c.head().id;
    c.failure = true;
    c.tick();
    CHECK(!c.consumer.target && !c.config.snapshot() && !c.config.current(a.part));
    CHECK(!c.config.diagnostic().empty() && c.config.edit(id, {}, ok) == Error::Stale);
    c.failure = false;
    c.tick();
    CHECK(c.consumer.target == c.live.target_id && !c.consumer.releases && c.head().id == id);
    CHECK(c.disk.reads == 2 && c.consumer.batches.size() == 2);
    std::puts("PASS T07 offline module wait/missing exports, no window, empty five slots, snapshot failure pauses and recovers without reapplying");
}

void transitions(const fs::path& root) {
    Client single(root / "single");
    put(path(single.disk, a), serialized(a, {{}, {{left, Rule::BlinkLeft}}, false}));
    single.wear(a, 1, 1);
    single.tick();
    CHECK(single.consumer.active.at(a).size() == 1);
    CHECK(single.edit({}) == Error::None);
    single.tick(1);
    CHECK(single.consumer.active.at(a).empty());
    CHECK(single.config.setAutomatic(false, 2, ok) == Error::None);
    single.tick(2);
    CHECK(single.consumer.active.at(a).empty() && single.consumer.enumerations == 1);
    std::puts("PASS T08 last binding removed without manual entries clears authorization without enumeration");
    Client c(root);
    auto& out = c.consumer;
    put(path(c.disk, a), serialized(a, sample));
    put(path(c.disk, b), serialized(b, sample));
    c.wear(a, 1, 1);
    c.wear(body, 3, 3);
    out.reject = Error::Rejected;
    c.tick();
    CHECK(out.batches.size() == 2 && out.batches[0].at(left) == sample.manual.at(left));
    CHECK(out.batches[1].at(right) == 0 && out.active[a].size() == 2 && !out.active[a].contains(left));
    CHECK(out.hidden[a] && out.active[a].contains(other) && !out.batches[0].contains(other));
    auto changed = sample;
    changed.manual[left] = .1f;
    CHECK(c.edit(changed) == Error::Unavailable);
    out.reject = Error::None;
    c.tick(249);
    CHECK(out.batches.size() == 2);
    c.tick(250);
    CHECK(out.batches.size() == 3 && out.active[a].size() == 3);
    const auto old = c.head().id;
    out.available.insert(missingKey);
    c.wear(a, 1, 10);
    c.tick(300);
    CHECK(out.batches.size() == 4 && out.batches.back().size() == 1 && out.batches.back().contains(missingKey));
    CHECK(c.config.edit(old, {}, ok) == Error::Stale && !out.releases);
    const auto reads = c.disk.reads;
    c.tick(301); // retained preview
    CHECK(out.batches.size() == 4 && reads == c.disk.reads && c.head().id.generation == 10);
    out.events.clear();
    c.disk.reading = [&] { out.events.push_back("read"); };
    c.wear(b, 5, 6);
    c.tick(400);
    CHECK(out.releases == 1 && c.config.current(body.part)->id.wear == 3);
    CHECK(out.events == std::vector<std::string>({"release", "read", "manual", "manual", "manual", "authorize"}));
    CHECK(!out.active.contains(a) && !out.hidden.contains(a));
    c.wear(b, 7, 8);
    c.tick(500);
    CHECK(out.releases == 2);
    ++c.live.target_id;
    c.tick(600);
    CHECK(out.releases == 4 && c.head().id.target == 2 && out.target == 2);
    const auto count = out.batches.size();
    c.live.wear[a.part] = 0;
    c.tick(700);
    CHECK(!c.config.current(a.part) && !out.active.contains(b));
    c.live.wear[a.part] = 7;
    c.tick(800);
    CHECK(out.batches.size() == count && out.active[b].size() == 3);
    CHECK(c.config.unsaved().empty() && c.snapshots == c.wakes + c.rechecks);
    c.wear(a, 15, 20);
    out.reject = Error::Stale;
    c.tick(900);
    CHECK(!out.target && !c.config.snapshot() && c.config.delay(900, false) == 0);
    out.reject = Error::None;
    c.tick(901);
    CHECK(out.target == c.live.target_id && out.active.at(a).size() == 3);
    std::puts("PASS T08 shared round, per-mesh baseline/reject/retry, no implicit writes, reload/retain, stale, release-read-manual-authorize, rewear, address reuse");
}

void measure(const fs::path& root, std::string mode, unsigned rounds, unsigned interval) {
    Client c(root / mode);
    put(path(c.disk, a), serialized(a, sample));
    put(path(c.disk, b), serialized(b, sample));
    c.wear(a, 1, 1);
    c.tick();
    CHECK(c.config.delay(0, mode == "slow" || mode == "drag") == interval);
    c.disk.reads = c.wakes = c.snapshots = c.rechecks = c.consumer.enumerations = 0;
    c.consumer.batches.clear();
    c.consumer.visibilityCalls = 0;
    c.disk.slowMs = mode == "slow" ? 35 : 0;
    double maxWork{}, total{}, maxGap{}, maxApply{};
    unsigned edits{};
    auto lastStart = steady_clock::now();
    for (unsigned i = 1; i <= rounds; ++i) {
        if (mode == "swap" || mode == "slow") c.wear(i % 2 ? b : a, 10 + i, 20 + i);
        const auto now = i * interval;
        const auto start = steady_clock::now();
        if (i > 1) maxGap = std::max(maxGap, duration<double, std::milli>(start - lastStart).count());
        lastStart = start;
        c.flush(now);
        c.tick(now);
        const auto applied = steady_clock::now();
        if (mode == "drag") {
            auto data = sample;
            data.manual[left] = static_cast<float>(i) / rounds;
            CHECK(c.edit(data) == Error::None);
            ++edits;
            if (i == rounds) { c.config.saveAll(); c.flush(now); }
        }
        auto elapsed = duration<double, std::milli>(steady_clock::now() - start).count();
        total += elapsed;
        maxWork = std::max(elapsed, maxWork);
        if (mode == "swap" || mode == "slow")
            maxApply = std::max(maxApply, duration<double, std::milli>(applied - start).count());
        if (i < rounds) std::this_thread::sleep_for(milliseconds(interval));
    }
    if (mode == "idle" || mode == "drag") {
        CHECK(!c.disk.reads && !c.rechecks && !c.consumer.enumerations && c.consumer.batches.empty());
        CHECK(!c.consumer.visibilityCalls && c.disk.writes == (edits ? 1u : 0u));
    } else CHECK(c.rechecks == rounds && c.disk.reads == rounds && c.consumer.enumerations == rounds);
    CHECK(c.config.unsaved().empty());
    std::printf("T09 %s wait_ms=%u wakes=%u normal=%u recheck=%u reads=%u writes=%u enum=%u batches=%zu edits=%u pending=%zu work_avg_ms=%.3f max_ms=%.3f max_gap_ms=%.3f change_to_apply_max_ms=%.3f\n",
        mode.c_str(), interval, c.wakes, c.snapshots - c.rechecks, c.rechecks, c.disk.reads, c.disk.writes,
        c.consumer.enumerations, c.consumer.batches.size(), edits, c.config.unsaved().size(),
        total / rounds, maxWork, maxGap, maxApply);
}
}

int wmain(int argc, wchar_t** argv) {
    CHECK(argc == 2);
    const fs::path root = fs::absolute(argv[1]);
    CHECK(fs::create_directory(root));
    pathsAndFormat(root / "paths");
    invalidFiles(root / "invalid");
    capacity(root / "capacity");
    conflicts(root / "conflicts");
    preferencesTest(root / "preferences");
    discovery(root / "discovery");
    transitions(root / "transitions");
    measure(root, "idle", 9, idleMs);
    measure(root, "swap", 12, idleMs);
    measure(root, "slow", 6, 8);
    measure(root, "drag", 100, 8);
    manualSave(root / "manual");
    std::puts("PASS T09 no stable I/O or duplicate application, drag saved explicitly");
}
