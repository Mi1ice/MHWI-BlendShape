// Included by preview.cpp to exercise the actual View and the offline Runtime.
#include "../FaceHairHooks.hpp"
#include <thread>

namespace visibility_test {
namespace v = morphgui::visibility;

struct Entries {
    bool legacyLoaded{}, supportedBuild{true}, race{}, restoreFailure{}, stuck{};
    unsigned failAt{3}, calls{};
    std::array<int, 3> table{};
    bool legacy() const { return legacyLoaded; }
    bool supported() const { return supportedBuild; }
    bool matches(bool installed) const {
        return std::ranges::all_of(table, [&](int item) { return item == int(installed); });
    }
    bool remaining() const { return std::ranges::find(table, 1) != table.end(); }
    bool replace(unsigned i, bool install, bool& unsafe) {
        ++calls;
        if (!install && stuck) return false;
        if (install && i == failAt) {
            if (race) table[0] = 2;
            if (restoreFailure) { table[i] = 1; unsafe = true; }
            return false;
        }
        if (table[i] != int(!install)) return false;
        table[i] = int(install);
        return true;
    }
};

void drawChecks() {
    v::Filter filter;
    filter.status = v::Status::Ready;
    constexpr uintptr_t game = 0x140000000;
    std::vector<uintptr_t> person(0x12700 / 8), bridge(0x400 / 8), face(0xa00 / 8);
    uintptr_t hair = game + v::entries[1].table, lens = game + v::entries[2].table;
    const auto owner = reinterpret_cast<uintptr_t>(person.data());
    const uintptr_t units[]{reinterpret_cast<uintptr_t>(face.data()),
                            reinterpret_cast<uintptr_t>(&hair), reinterpret_cast<uintptr_t>(&lens)};
    person[0] = game + 0x34a6d18;
    person[0x126c8 / 8] = reinterpret_cast<uintptr_t>(bridge.data());
    bridge[0] = game + 0x324a830;
    bridge[0x60 / 8] = bridge[0xf0 / 8] = owner;
    bridge[0x370 / 8] = units[1];
    bridge[0x3f0 / 8] = units[0];
    face[0] = game + v::entries[0].table;
    face[0x9c8 / 8] = units[2];
    const auto end = v::Clock::now() + std::chrono::seconds(30);
    const v::Grant grant{1, owner, {11, 22}, end};
    for (unsigned i = 0; i < 3; ++i) {
        auto unit = units[i];
        unsigned cases{};
        auto check = [&](unsigned expected, int start = -2, int finish = -1, bool renew = false) {
            ++cases;
            unsigned original{}, ticks{};
            filter.draw([&](auto address) {
                if (renew) {
                    auto newer = grant;
                    newer.until += std::chrono::seconds(1);
                    filter.publish(newer);
                }
                return v::owns(game, address, static_cast<v::Part>(i), unit);
            }, [&] { ++original; }, [&] {
                return end + v::Clock::duration(ticks++ ? finish : start);
            });
            assert(original == expected);
        };
        filter.publish({});
        check(1);
        filter.publish(grant);
        check(0);
        check(1, 0, 0);
        check(1, 1, 1);
        for (bool renew : {false, true}) for (int finish : {0, 1}) {
            filter.publish(grant);
            check(1, -1, finish, renew);
        }
        filter.publish(grant);
        AcquireSRWLockExclusive(&filter.gate);
        check(1);
        ReleaseSRWLockExclusive(&filter.gate);
        for (auto* value : {&person[0], &person[0x126c8 / 8], &bridge[0], &bridge[0x60 / 8],
                            &bridge[0xf0 / 8], reinterpret_cast<uintptr_t*>(unit)}) {
            const auto old = std::exchange(*value, 0);
            check(1);
            *value = old;
        }
        if (i == 2) {
            const auto old = std::exchange(face[0], hair);
            check(1);
            face[0] = old;
        }
        uintptr_t unrelated = game + v::entries[i].table;
        unit = reinterpret_cast<uintptr_t>(&unrelated);
        check(1);
        unit = 0;
        check(1);
        unit = 1;
        check(1);
        unit = units[i];
        filter.publish({2, 1, {44}, end});
        check(1);
        filter.publish(grant);
        filter.disabled = true;
        check(1);
        filter.disabled = false;
        std::printf("PASS PR005 T04/T05 part=%u cases=%u original mismatches=0 expired skips=0\n", i, cases);
    }
    const v::Grant alternate{2, 3, {33, 44, 55}, end + std::chrono::seconds(1)};
    std::atomic_bool running{true};
    unsigned reads{};
    std::thread writer([&] {
        for (unsigned i = 0; i < 100000; ++i) filter.publish(i % 2 ? grant : alternate);
        running = false;
    });
    do {
        if (!TryAcquireSRWLockShared(&filter.gate)) continue;
        const auto copy = filter.published;
        ReleaseSRWLockShared(&filter.gate);
        assert(copy == grant || copy == alternate);
        ++reads;
    } while (running || !reads);
    writer.join();
    std::printf("PASS PR005 T04 coherent reads=%u publications=100000\n", reads);
}

void page(morphgui::View& view) {
    ImGui::CreateContext();
    auto& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.DisplaySize = {1000, 700};
    unsigned char* pixels{};
    int w{}, h{};
    io.Fonts->GetTexDataAsRGBA32(&pixels, &w, &h);
    // A release over the same slot must not carry a click to a new selection.
    auto frame = [&] {
        ImGui::NewFrame();
        ImGui::SetNextWindowPos({0, 0});
        ImGui::SetNextWindowSize({850, 600});
        ImGui::Begin("visibility gesture");
        const float x = ImGui::GetCursorScreenPos().x + 5;
        view.visibilityPage();
        const float y = ImGui::GetItemRectMin().y + 5;
        ImGui::End();
        ImGui::Render();
        io.AddMousePosEvent(x, y);
    };
    frame();
    frame();
    auto& id = view.visibilityRows[gear.part].id;
    const auto original = id;
    for (unsigned field = 0; field < 4; ++field) {
        io.AddMouseButtonEvent(0, true);
        frame();
        assert(ImGui::GetActiveID());
        if (field == 0) id.file.model = "pl/f_equip/b/wst/mod/b.mod3";
        if (field == 1) ++id.target;
        if (field == 2) ++id.wear;
        if (field == 3) ++id.generation;
        io.AddMouseButtonEvent(0, false);
        frame();
        assert(view.expressions.commands.empty());
        id = original;
        frame();
    }
    std::puts("PASS PR005 T02 mouse release after model, target, wear or generation change posts no edit");
    for (int i = 0; i < 3; ++i) {
        ImGui::NewFrame();
        ImGui::SetNextWindowSize({850, 600});
        ImGui::Begin("visibility");
        const auto key = ImGui::GetID("panel-tabs");
        view.draw();
        auto* tabs = GImGui->TabBars.GetByKey(key);
        assert(tabs && tabs->Tabs.Size == 3);
        const auto third = tabs->Tabs[2].ID;
        if (!i) tabs->NextSelectedTabId = third;
        else assert(tabs->SelectedTabId == third);
        if (i == 1) {
            ImGui::PushOverrideID(third);
            ImGui::PushOverrideID(view.visibilityRows[gear.part].controlId());
            ImGui::ActivateItemByID(ImGui::GetID("隐藏基础脸、头发和眼部反光"));
            ImGui::PopID();
            ImGui::PopID();
        }
        ImGui::End();
        ImGui::Render();
    }
    ImGui::DestroyContext();
    assert(view.expressions.commands.size() == 1);
}

void failures(const cfg::fs::path& root, panel::EquipmentApi api, Sample& sample, const cfg::File& body) {
    for (unsigned scenario = 0; scenario < 14; ++scenario) {
        Entries hooks;
        using enum v::Status;
        auto expected = Failed;
        switch (scenario) {
        case 0: hooks.legacyLoaded = true; expected = Legacy; break;
        case 1: hooks.supportedBuild = false; expected = Unsupported; break;
        case 2: hooks.table.fill(2); expected = Conflict; break; // Renamed legacy
        case 3: hooks.table[1] = 2; expected = Conflict; break;
        case 4: hooks.failAt = 2; hooks.race = true; break;
        case 5: hooks.failAt = 1; hooks.stuck = true; expected = Unsafe; break;
        case 6: case 7: case 8: hooks.failAt = scenario - 6; break;
        case 9: case 10: case 11:
            hooks.failAt = scenario - 9; hooks.restoreFailure = true; expected = Unsafe; break;
        case 12: expected = Legacy; break;
        case 13: expected = Conflict; break;
        }
        cfg::Files files{root / std::to_string(scenario)};
        assert(cfg::fs::create_directory(files.game));
        seed(files, body, {{}, {}, true});
        const auto original = readConfig(files, body).original;
        morphgui::View view;
        view.preview.api = api;
        view.part = gear.part;
        view.mesh = 1;
        auto& config = view.configuration;
        std::recursive_mutex mutex;
        Source source;
        auto update = [&] {
            morphgui::Expressions::Lock lock(mutex);
            ++source.sequence;
            view.update(lock, source, sample, true);
        };
        config.discover(files, 0, api.snapshot, [](const auto&) {});
        const auto id = config.current(gear.part)->id;
        view.hideFaceHair(id, true);
        view.refresh = true;
        update();
        const auto sent = config.unsaved().at(gear).bytes;
        view.discover(files, hooks);
        update();
        if (scenario >= 12) {
            assert(view.filter.published.target);
            if (scenario == 12) hooks.legacyLoaded = true;
            else hooks.table[2] = 2;
            view.discover(files, hooks);
            update();
        }
        assert(view.filter.status == expected && !view.filter.published.target);
        assert(view.visibilityRows[body.part].saved && view.visibilityRows[body.part].hide);
        assert(view.visibilityRows[gear.part].pending && config.unsaved().at(gear).bytes == sent);
        if (scenario == 4) assert(hooks.table[0] == 2);
        if (scenario == 13) assert(hooks.table[2] == 2);
        const auto calls = hooks.calls;
        unsigned originals{};
        for (unsigned i = 0; i < 3; ++i)
            view.filter.draw([](auto) { return true; }, [&] { ++originals; });
        assert(originals == 3);
        view.edit(0, .35f, true);
        view.binding(id, wide1, cfg::Rule::BlinkLeft, true);
        view.hideFaceHair(id, false);
        do { update(); } while (!view.expressions.commands.empty());
        assert(view.expressions.session->HasControl());
        config.saveAll();
        config.flush(files, GetTickCount64());
        view.discover(files, hooks);
        update();
        const auto saved = readConfig(files, gear).equipment;
        assert(!saved.hideFaceHair && saved.manual.at(wide1) == .35f && saved.bindings.contains(wide1));
        assert(!view.unsaved && hooks.calls == calls && readConfig(files, body).original == original);
        assert(!view.filter.published.target && view.delay(false) > v::renewalMs);
        std::printf("T06 case=%u status=%d mutations=%u saved=1 pending retained=1 originals=3 retries=0\n",
                    scenario, int(expected), calls);
    }
    std::puts("PASS PR005 T06 installation faults preserve configuration, edits and expression control");
}

void check(const cfg::fs::path& root, panel::EquipmentApi api, Sample sample) {
    drawChecks();
    const cfg::File body{MHWI_BODY, "pl/f_equip/c/body/mod/c.mod3"};
    assert(cfg::fs::create_directory(root));
    CountedFiles files{{root}};
    cfg::Equipment original{{{{8, "missing"}, .3f}}, {{{8, "missing"}, cfg::Rule::LipOpen}}, true};
    seed(files, gear, original);
    seed(files, body, {{}, {}, true});
    api.snapshot = countedSnapshot;
    morphgui::View view;
    view.preview.api = api;
    view.part = gear.part;
    view.expressions.installation = morphgui::Expressions::Installation::Failed;
    Entries hooks;
    auto& config = view.configuration;
    auto& filter = view.filter;
    Source source;
    std::recursive_mutex mutex;
    auto tick = [&] {
        config.flush(files, GetTickCount64());
        view.discover(files, hooks);
        morphgui::Expressions::Lock lock(mutex);
        view.update(lock, source, sample, true);
    };
    auto id = [&] { return config.current(gear.part)->id; };
    auto grant = [&] {
        assert(filter.published.target && filter.published.until > v::Clock::now());
        return filter.published;
    };
    omitWaist = failSnapshot = false;
    tick();
    assert(grant().wear[gear.part] && grant().wear[body.part] && hooks.matches(true));
    assert(view.visibilityRows[gear.part].saved && !source.calls);
    page(view);
    {
        view.discover(files, hooks);
        filter.renew(config);
        const auto until = grant().until;
        morphgui::Expressions::Lock lock(mutex);
        view.expressions.drain(lock, [&] {
            // The next snapshot may block. Revoke before asking for it.
            const auto retained = filter.published;
            assert(!retained.wear[gear.part] && retained.wear[body.part] && retained.until == until);
        });
        view.update(lock, source, sample, true);
    }
    assert(!grant().wear[gear.part] && grant().wear[body.part]);
    assert(!view.visibilityRows[gear.part].saved && view.visibilityRows[gear.part].pending);
    original.hideFaceHair = false;
    std::string bytes;
    assert(cfg::encode(gear, {original}, bytes) == Error::None && config.unsaved().at(gear).bytes == bytes);
    tick();
    assert(readConfig(files, gear).original != bytes && view.unsaved == 1);
    config.saveAll();
    tick();
    assert(readConfig(files, gear).original == bytes && view.visibilityRows[gear.part].saved);
    view.hideFaceHair(config.current(body.part)->id, false);
    {
        morphgui::Expressions::Lock lock(mutex);
        view.expressions.drain(lock, [&] { assert(!filter.published.target); });
    }
    tick();
    assert(!filter.published.target);
    view.hideFaceHair(id(), true);
    tick();
    assert(grant().wear[gear.part] && !grant().wear[body.part] && view.visibilityRows[gear.part].pending);
    assert(view.unsaved == 2);
    view.discard();
    tick();
    assert(!view.unsaved && !grant().wear[gear.part] && grant().wear[body.part]);
    assert(readConfig(files, gear).original == bytes && readConfig(files, body).equipment.hideFaceHair);
    std::puts("PASS Feat-001 discard restores both saved face/hair grants without writing");
    view.hideFaceHair(config.current(body.part)->id, false);
    view.hideFaceHair(id(), true);
    do { tick(); } while (!view.expressions.commands.empty());
    auto stale = id();
    ++stale.generation;
    assert(view.unsaved == 2);
    config.saveAll();
    view.hideFaceHair(stale, false);
    tick();
    assert(view.visibilityError == Error::Stale && grant().wear[gear.part] && !view.unsaved);
    view.hideFaceHair(config.current(body.part)->id, true);
    tick();
    omitWaist = true;
    tick();
    assert(!grant().wear[gear.part] && grant().wear[body.part]);
    failSnapshot = true;
    tick();
    assert(!filter.published.target);
    failSnapshot = omitWaist = false;
    tick();
    assert(grant().wear[gear.part] && grant().wear[body.part]);
    hooks.legacyLoaded = true;
    tick();
    assert(filter.status == v::Status::Legacy && !filter.published.target && hooks.matches(false));
    assert(view.visibilityRows[gear.part].saved && view.visibilityRows[gear.part].hide);
    view.hideFaceHair(id(), false);
    tick();
    config.saveAll();
    tick();
    assert(!readConfig(files, gear).equipment.hideFaceHair && !filter.published.target);
    std::puts("PASS PR005 T01/T02/T03 third tab edit, V1 bytes, saved/pending, OR, stale, no wear, failure, late legacy");
    failures(root, api, sample, body);
}
}
