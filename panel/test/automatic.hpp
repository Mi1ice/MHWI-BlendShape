// Included by preview.cpp to share its Runtime host, V4 fixture and batch log.
namespace {
unsigned snapshots{}, bodyMeshes{}, waist0{}, waist1{};
bool omitWaist{}, failSnapshot{};
uint64_t bodyHandle{}, waistHandle{};

int countedSnapshot(MHWI_CharacterSnapshot* out) {
    ++snapshots;
    if (failSnapshot || !MHWI_GetCharacterSnapshot(out)) return 0;
    if (omitWaist) out->wear[MHWI_WAIST] = 0;
    bodyHandle = out->equipment[MHWI_BODY].generation;
    waistHandle = out->equipment[MHWI_WAIST].generation;
    return 1;
}

struct CountedFiles : cfg::Files {
    unsigned preferences{}, equipment{};
    bool replaceDuringLoad{}, switchPlayer{};
    std::vector<cfg::File> saved;

    Error load(const cfg::File& file, cfg::Document& out) {
        ++(file == cfg::preferences ? preferences : equipment);
        auto result = Files::load(file, out);
        if (file == gear && switchPlayer) {
            switchPlayer = false;
            put(fixture_manager + 0xae40, Address{0x930000});
            put(player + 0x12600, Address{0x930000});
            put(fixture_manager + 0x48, mhwi::equipment::Entry{0x930000, 1, -1, player});
        }
        if (file == gear && replaceDuringLoad) {
            replaceDuringLoad = false;
            equip(0xe50000, gear.model.c_str(), {1, 0, 0, 0, 0, 0, 1}, MHWI_WAIST);
        }
        return result;
    }
    Error save(const cfg::File& file, const cfg::Bytes& before, const std::string& bytes) {
        saved.push_back(file);
        return Files::save(file, before, bytes);
    }
};

void checkAutomatic(const cfg::fs::path& root, panel::EquipmentApi api, Sample sample, auto fixture) {
    using enum m::Rule;
    const cfg::File body{MHWI_BODY, "pl/f_equip/c/body/mod/c.mod3"};
    const cfg::Key aa{0, "AA"};
    const m::Target eye{gear.part, 1, gear.model, wide1.second}, lips{body.part, 0, body.model, aa.second};
    assert(cfg::fs::create_directory(root));
    CountedFiles files{{root}};
    api.snapshot = countedSnapshot;
    api.write = writeBatch;
    api.status = queryStatus;
    api.mesh = [](uint64_t h, uint32_t mesh, uint32_t* count) {
        if (h == bodyHandle) {
            assert(mesh == 0);
            ++bodyMeshes;
        } else {
            assert(h == waistHandle && mesh <= 1);
            ++(mesh == 0 ? waist0 : waist1);
        }
        return MHWI_EquipmentMesh(h, mesh, count);
    };
    api.weight = [](uint64_t h, uint32_t mesh, uint32_t key, float* value) {
        int read = MHWI_GetEquipmentKeyWeight(h, mesh, key, value);
        if (read) std::printf("read original %llu/%u/%u=%.6g\n", h, mesh, key, *value);
        return read;
    };
    std::recursive_mutex mutex;
    morphgui::View view;
    view.preview.api = api;
    view.part = gear.part;
    auto& config = view.configuration;
    auto& state = view.expressions;
    Source source;
    source.trace = true;
    unsigned round{};
    auto tick = [&](bool fresh = true) {
        ++round;
        if (fresh) ++source.sequence;
        const auto before = snapshots;
        writes.clear();
        config.flush(files, GetTickCount64());
        config.discover(files, GetTickCount64(), api.snapshot, [](const auto&) {});
        morphgui::Expressions::Lock lock(mutex);
        std::printf("round=%u input=%llu commands=%zu\n", round, source.sequence, state.commands.size());
        const bool active = view.update(lock, source, sample, true);
        unsigned selected{}, eligible{}, controlled{}, restoring{};
        for (auto& e : state.session->Entries()) {
            if (!state.slots[e.binding.target.part].id.wear) continue;
            selected += e.selected;
            eligible += e.selected && e.authorized && e.handle && !e.restoring;
            controlled += e.original && !e.restoring;
            restoring += e.restoring;
        }
        const auto* waist = config.current(gear.part);
        std::printf("round=%u snapshots=%u target=%llu waist=%llu/%llu selected=%u eligible=%u control=%u restore=%u pending=%zu latest=%u\n",
            round, snapshots - before, config.snapshot() ? config.snapshot()->target_id : 0,
            waist ? waist->id.wear : 0, waist ? waist->id.generation : 0,
            selected, eligible, controlled, restoring, config.unsaved().size(), source.calls);
        return active;
    };
    auto id = [&] { return config.current(gear.part)->id; };
    auto binding = [&](bool on) { view.binding(id(), wide1, BlinkLeft, on); };
    auto checkCommand = [&](const char* name, const cfg::File& file, bool expected) {
        state.post([&, name, file, expected] {
            assert(state.error == Error::None);
            const auto& item = config.unsaved().at(file);
            cfg::Document doc;
            assert(cfg::decode(file, item.bytes, doc) == Error::None);
            assert((file == gear ? doc.equipment.bindings.contains(wide1) : doc.automatic) == expected);
            assert(state.session->Controls(id().wear, eye));
            std::printf("round=%u accepted %s version=%llu lock=1 bytes=%s\n",
                        round, name, item.version, item.bytes.c_str());
        });
    };
    // Synthetic upper-lid displacement produces 0.8 with the unchanged C2 calibration.
    auto blink = [&](float y) {
        for (unsigned i = 5; i <= 8; ++i) sample.standard.pose.bones[g::bones[i].index].translation[1] = y;
    };
    constexpr float partial = .05492193f;
    blink(partial);
    equip(0xd50000, gear.model.c_str(), {1, 0, 0, 0, 0, 0, 1}, gear.part);
    cfg::Equipment original{{{wide1, .25f}, {{9, "absent"}, .77f}}, {{wide1, BlinkLeft}}, true};
    seed(files, gear, original);
    seed(files, body, {{}, {{aa, LipOpen}}});
    files.replaceDuringLoad = true;
    rejectMesh = 1;
    snapshots = 0;
    assert(tick() && snapshots == 2 && !config.current(gear.part)->ready());
    const auto chest = config.current(body.part)->id;
    assert(state.session->Controls(chest.wear, lips) && request(chest.generation, 0, 0) == 0);
    assert(tick() && !state.session->Controls(id().wear, eye) && writes.front().result == MHWI_GROUP_REJECTED);
    rejectMesh = UINT32_MAX;
    assert(state.enabled && !readConfig(files, cfg::preferences).original && !view.refresh);
    std::puts("PASS PR004 T01/T03 hidden discovery rechecks delayed read, rejected baseline isolated, valid zero controls body");
    Sleep(260);
    assert(tick(false) && request(id().generation, 1, 0) == .25f);
    refusedWaist = id().generation;
    assert(tick() && !state.session->Controls(id().wear, eye));
    refusedWaist = 0;
    assert(tick(false) && writes.empty());
    auto driven = [&] {
        assert(state.session->Controls(id().wear, eye));
        assert(std::abs(request(id().generation, 1, 0) - .8f) < 1e-6f);
    };
    assert(tick());
    driven();
    auto& session = *state.session;
    // Edit a previously unconfigured key and let a new binding take it over.
    // Discard must release that control before restoring the pre-edit request.
    const m::Target extra{gear.part, 0, gear.model, aa.second};
    const auto originalBytes = readConfig(files, gear).original;
    assert(MHWI_SetEquipmentKey(id().generation, 0, 1, .43f));
    binding(false);
    assert(tick() && !session.Controls(id().wear, eye));
    view.refreshPreview();
    view.edit(1, .73f);
    assert(tick() && request(id().generation, 0, 1) == .73f);
    view.binding(id(), aa, BlinkLeft, true);
    assert(tick() && session.Controls(id().wear, extra));
    view.discard();
    assert(tick() && !view.unsaved && !session.Controls(id().wear, extra));
    assert(session.Controls(chest.wear, lips) && config.current(gear.part)->value.equipment == original);
    Sleep(260);
    assert(tick() && request(id().generation, 0, 1) == .43f && readConfig(files, gear).original == originalBytes);
    driven();
    std::puts("PASS Feat-001 discard releases new control, restores unconfigured original and resumes saved binding");
    for (bool fail : {false, true}) {
        if (fail) refusedWaist = id().generation;
        binding(false);
        checkCommand("unbind", gear, false);
        binding(true);
        checkCommand("bind", gear, true);
        binding(false); // Queued against the original selection, before either command executes.
        assert(tick() && state.commands.empty() && session.Controls(chest.wear, lips));
        assert(state.error == Error::Stale && config.current(gear.part)->value.equipment.bindings.contains(wide1));
        assert(writes.front().members.front().weight == .25f);
        assert(session.Controls(id().wear, eye) == fail);
        if (fail) {
            driven();
            refusedWaist = 0;
            assert(tick(false) && !session.Controls(id().wear, eye));
        }
        assert(request(id().generation, 1, 0) == .25f && tick());
        driven();
    }
    std::puts("PASS PR004 T10 unbind+bind in one drain, accepted and rejected restore, independent body, fresh read before drive");

    config.saveAll();
    auto toggle = [&] {
        view.automatic(false);
        checkCommand("off", cfg::preferences, false);
        view.automatic(true);
        checkCommand("on", cfg::preferences, true);
    };
    toggle();
    refusedWaist = id().generation;
    assert(tick() && state.commands.empty() && !session.Controls(chest.wear, lips));
    assert(tick() && session.Controls(chest.wear, lips));
    for (int i = 0; i < 6; ++i) {
        assert(tick());
        driven();
        for (const auto& batch : writes) for (const auto& w : batch.members)
            if (w.handle == refusedWaist) assert(w.weight == .25f && batch.result == MHWI_GROUP_REJECTED);
    }
    assert(writes.empty());
    Sleep(260);
    refusedWaist = 0;
    assert(tick() && !session.Controls(id().wear, eye) && request(id().generation, 1, 0) == .25f);
    assert(tick());
    driven();
    view.automatic(false);
    assert(!tick() && request(id().generation, 1, 0) == .25f);
    view.automatic(true);
    assert(tick());
    driven();
    std::puts("PASS PR004 T11 off+on, split rejection, other slot reacquired, slow retry, next exit restores original");

    sample.standard.chainComplete[g::bones[7].index] = 0;
    source.status = n::PoseStatus::Partial;
    assert(tick() && session.Controls(chest.wear, lips) && !session.Controls(id().wear, eye));
    sample.standard.chainComplete[g::bones[7].index] = 1;
    sample.standard.chainComplete[g::bones[33].index] = 0;
    assert(tick() && !session.Controls(chest.wear, lips));
    driven();
    sample.standard.chainComplete[g::bones[33].index] = 1;
    source.status = n::PoseStatus::Ready;
    assert(tick() && tick(false) && writes.empty());
    for (auto status : {n::PoseStatus::Stale, n::PoseStatus::SourceLost}) {
        source.status = status;
        assert(tick() && !session.HasControl() && request(id().generation, 1, 0) == .25f);
        source.status = n::PoseStatus::Ready;
        assert(tick());
        driven();
    }
    std::puts("PASS PR004 T04 Partial independent channels, NoUpdate, stale and lost capture recover");

    auto measurements = [&](const char* label, int rounds, bool drive, bool restore) {
        const auto start = GetTickCount64();
        const auto polls = source.calls;
        unsigned attempts{};
        snapshots = bodyMeshes = waist0 = waist1 = files.preferences = files.equipment = 0;
        for (int i = 0; i < rounds; ++i) {
            const bool active = tick();
            assert(active == drive && config.unsaved().empty());
            if (restore) for (const auto& batch : writes) {
                assert(batch.result == MHWI_GROUP_REJECTED && batch.members.size() == 1);
                assert(batch.members.front().weight == .25f);
                ++attempts;
                std::printf("restore attempt=%u elapsed=%llu ms\n", attempts, GetTickCount64() - start);
            }
            Sleep(config.delay(GetTickCount64(), active, session.NextRestore()));
        }
        std::printf("T12 %s ms=%llu rounds=%d snapshot=%u body0=%u waist0=%u waist1=%u equipment=%u preferences=%u Latest=%u attempts=%u\n",
            label, GetTickCount64() - start, rounds, snapshots, bodyMeshes, waist0, waist1,
            files.equipment, files.preferences, source.calls - polls, attempts);
        assert(snapshots == unsigned(rounds) && !bodyMeshes && !waist0 && !waist1 && !files.equipment && !files.preferences);
        assert(source.calls - polls == (drive ? unsigned(rounds) : 0u) && (!restore || attempts >= 3));
    };
    measurements("driving", 24, true, false);
    failSnapshot = true;
    const auto calls = source.calls;
    assert(!tick() && source.calls == calls && !state.slots[gear.part].id.wear && writes.empty() && session.HasControl());
    failSnapshot = false;
    assert(tick() && !session.HasControl() && request(id().generation, 1, 0) == .25f);
    assert(tick());
    driven();
    omitWaist = true;
    assert(tick() && !state.slots[gear.part].id.wear && session.Controls(chest.wear, lips) && writes.empty());
    omitWaist = false;
    assert(tick() && request(id().generation, 1, 0) == .25f && !session.Controls(id().wear, eye));
    assert(tick());
    driven();
    const auto old = id();
    toggle();
    refusedWaist = old.generation;
    assert(tick() && session.Controls(old.wear, eye));
    omitWaist = true;
    assert(tick() && session.Controls(chest.wear, lips));
    assert(session.Controls(old.wear, eye));
    refusedWaist = 0;
    LARGE_INTEGER beforeSwap{};
    QueryPerformanceCounter(&beforeSwap);
    equip(0xf50000, gear.model.c_str(), {1, 0, 0, 0, 0, 0, 1}, gear.part);
    omitWaist = false;
    source.ticks = beforeSwap.QuadPart; // Fresh for body only, captured before the waist swap.
    auto& upperLip = sample.standard.pose.bones[g::bones[33].index].translation[1];
    upperLip = 10;
    const auto enumerated = bodyMeshes;
    view.binding(old, wide1, BlinkLeft, false);
    assert(tick() && id().wear != old.wear && state.error == Error::Stale);
    assert(!session.Controls(old.wear, eye) && !session.Controls(id().wear, eye));
    assert(session.Controls(chest.wear, lips) && session.Last().sequence == source.sequence && bodyMeshes == enumerated);
    assert(writes.size() == 2 && writes[0].members[0].handle == id().generation);
    assert(request(chest.generation, 0, 0) == 1 && writes[1].members[0].handle == chest.generation);
    std::printf("release=wear-changed old=%llu new=%llu\n", old.wear, id().wear);
    upperLip = 0;
    source.ticks = INT64_MAX;
    assert(tick());
    driven();
    const auto previous = id();
    failSnapshot = true;
    assert(!tick() && session.HasControl());
    put(fixture_manager + 0xae40, Address{0x920000});
    put(player + 0x12600, Address{0x920000});
    put(fixture_manager + 0x48, mhwi::equipment::Entry{0x920000, 1, -1, player});
    failSnapshot = false;
    view.binding(previous, wide0, BlinkRight, true);
    source.ticks = 1;
    assert(tick() && id().target != previous.target && !session.HasControl() && state.error == Error::Stale);
    assert(writes.size() == 1 && writes.front().members.front().handle == id().generation);
    std::printf("release=target-changed old=%llu new=%llu\n", previous.target, id().target);
    source.ticks = INT64_MAX;
    assert(tick());
    driven();
    std::puts("PASS PR004 T05/T11 snapshot failure, missing wear, new wear during failed restore, new target same address, late check and uncheck");

    // A second rule cannot replace this one. A late cancellation for that rule must do nothing.
    view.binding(id(), wide1, BlinkRight, true);
    assert(tick() && state.error == Error::Rejected && config.unsaved().empty());
    view.binding(id(), wide1, BlinkRight, false);
    assert(tick() && state.error == Error::Stale && config.unsaved().empty());
    binding(true);
    assert(tick() && state.error == Error::None && config.unsaved().empty());
    view.refreshPreview();
    view.edit(1, .33f, true);
    assert(tick() && tick() && view.unsaved && readConfig(files, gear).equipment == original);
    config.saveAll();
    assert(tick() && config.unsaved().empty());
    original.manual[aa] = .33f;
    assert(readConfig(files, gear).equipment == original);
    std::printf("driving disk=%s\n", readConfig(files, gear).original->c_str());
    auto reorder = [&] {
        fixture("2\n\"收紧\" all -1 0 0\nend\n\"加宽\" all 6 0 0\nend\n");
        assert(MHWI_ReloadEquipmentPreviewChecked(id().generation, 1) == MHWI_PREVIEW_LOADED);
    };
    const auto bodyBefore = bodyMeshes;
    reorder();
    assert(tick() && bodyMeshes == bodyBefore && session.Controls(config.current(body.part)->id.wear, lips));
    assert(request(id().generation, 1, 1) == .8f);
    binding(false);
    assert(tick() && !session.Controls(id().wear, eye) && request(id().generation, 1, 1) == .25f);
    config.saveAll();
    original.bindings.clear();
    assert(tick() && readConfig(files, gear).equipment == original);
    assert(MHWI_SetEquipmentKey(id().generation, 1, 1, .51f));
    binding(true);
    assert(tick() && request(id().generation, 1, 1) == .8f);
    binding(false);
    refusedWaist = id().generation;
    assert(tick() && session.Controls(id().wear, eye));
    refusedWaist = 0;
    failMesh = 1;
    fixture("1\n\"加宽\" all 6 0 0\nend\n");
    assert(MHWI_ReloadEquipmentPreviewChecked(id().generation, 1) == MHWI_PREVIEW_LOADED);
    assert(tick() && session.Controls(id().wear, eye) && writes.empty());
    failMesh = UINT32_MAX;
    Sleep(260);
    assert(tick() && !session.Controls(id().wear, eye) && request(id().generation, 1, 0) == .51f);
    assert(readConfig(files, gear).equipment == original);
    equip(0xa50000, "pl/f_equip/b/wst/mod/b.mod3", {1}, gear.part);
    assert(tick() && writes.empty());
    equip(0xb50000, gear.model.c_str(), {1, 0, 0, 0, 0, 0, 1}, gear.part);
    assert(tick() && !session.Controls(id().wear, eye) && request(id().generation, 1, 0) == .25f);
    std::puts("PASS PR004 T02/T06/T08 0.25 -> 0.8 -> reorder -> 0.25, external 0.51, restore after query failure, isolation and A-B-A");

    binding(true);
    assert(tick() && view.unsaved);
    config.saveAll();
    assert(tick());
    driven();
    refusedWaist = id().generation;
    view.automatic(false);
    for (int i = 0; i < 5; ++i) tick();
    assert(!state.enabled && session.Controls(id().wear, eye));
    measurements("restore-only", 5, false, true);
    refusedWaist = 0;
    assert(!tick() && !session.HasControl());
    assert(writes.size() == 1 && writes.front().result == MHWI_GROUP_ACCEPTED);
    assert(request(id().generation, 1, 0) == .25f);
    std::printf("release=restore-accepted wear=%llu read=0.25\n", id().wear);
    const auto disk = readConfig(files, gear).original;
    assert(!readConfig(files, cfg::preferences).automatic);
    const auto paused = source.calls;
    config = {};
    state.session.reset();
    equip(0x1050000, gear.model.c_str(), {1, 0, 0, 0, 0, 0, 1}, gear.part);
    assert(!tick() && !state.enabled && state.session->Entries().size() == 2);
    assert(request(id().generation, 1, 0) == .25f && readConfig(files, gear).original == disk && source.calls == paused);
    const auto beforeRead = id();
    config = {};
    files.switchPlayer = true;
    assert(!tick() && id().target != beforeRead.target && !config.current(gear.part)->ready());
    assert(writes.empty() && state.session->Entries().empty() && source.calls == paused);
    assert(!tick() && !state.enabled && state.session->Entries().size() == 2 && source.calls == paused);
    std::puts("PASS PR004 T01/T07 character replaced during file read, old results discarded, preference stays off");
    measurements("disabled", 4, false, false);
    view.automatic(true);
    assert(tick() && source.calls > paused && tick() && readConfig(files, cfg::preferences).automatic);
    binding(false);
    view.binding(config.current(body.part)->id, aa, LipOpen, false);
    view.automatic(false);
    assert(!tick() && state.session->Entries().empty());
    assert(view.unsaved == 2);
    config.saveAll();
    files.saved.clear();
    assert(!tick() && files.saved.size() == 3 && files.saved.front() == cfg::preferences);
    view.automatic(true);
    assert(!tick() && !tick());
    measurements("idle", 4, false, false);
    const auto pref = root / "nativePC/plugins/MHWI-BlendShape-Panel.json";
    const auto json = (root / "nativePC" / gear.model).replace_extension(".json");
    assert(SetFileAttributesW(pref.c_str(), FILE_ATTRIBUTE_READONLY));
    view.automatic(false);
    assert(!tick() && !tick() && !state.enabled && view.failedSave == cfg::preferences);
    assert(readConfig(files, cfg::preferences).automatic && view.configurationError.find("Panel.json") != std::string::npos);
    assert(SetFileAttributesW(pref.c_str(), FILE_ATTRIBUTE_NORMAL));
    config.retryPreference();
    assert(!tick() && !readConfig(files, cfg::preferences).automatic);
    assert(SetFileAttributesW(json.c_str(), FILE_ATTRIBUTE_READONLY));
    binding(true);
    assert(!tick() && view.unsaved && !view.failedSave);
    config.saveAll();
    assert(!tick() && view.failedSave == gear && readConfig(files, gear).equipment.bindings.empty());
    const auto unsavedBinding = config.unsaved().at(gear);
    equip(0xa50000, "pl/f_equip/b/wst/mod/b.mod3", {1}, gear.part);
    assert(!tick() && state.session->Entries().empty());
    equip(0x1150000, gear.model.c_str(), {1, 0, 0, 0, 0, 0, 1}, gear.part);
    assert(!tick() && state.session->Entries().empty() && !view.unsaved);
    binding(true);
    assert(!tick() && config.unsaved().at(gear).bytes == unsavedBinding.bytes);
    assert(SetFileAttributesW(json.c_str(), FILE_ATTRIBUTE_NORMAL));
    seed(files, gear, {});
    config.saveAll();
    assert(!tick() && config.unsaved().at(gear).write.error == Error::Conflict);
    assert(readConfig(files, gear).equipment == cfg::Equipment{});
    assert(files.save(gear, readConfig(files, gear).original, *unsavedBinding.original) == Error::None);
    config.saveAll();
    assert(!tick() && !view.unsaved && readConfig(files, gear).original == unsavedBinding.bytes);
    std::puts("PASS PR004 T08 read-only preference and binding, discard on rewear, conflict and retry");
    std::ofstream(pref) << "broken";
    seed(files, gear, {{}, {{wide1, BlinkLeft}}});
    config = {};
    state.session.reset();
    assert(!tick() && !state.enabled && config.preferenceError() == Error::Invalid && !view.configurationError.empty());
    assert(!state.session->HasControl() && config.unsaved().empty());
    std::puts("PASS PR004 T01/T07/T08/T12 hidden restart disabled, explicit enable, preference first, empty bindings, corrupt preference fails closed");
}
}
