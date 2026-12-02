// Console entry point only. Including the unmodified diagnostic runtime lets the
// fixture attach a log file to its real attempt reporter without starting it.
#include "equipment_runtime.cpp"

static_assert(sizeof(void*) == 8);
extern "C" uint32_t owned_score(uint32_t, uint32_t);
namespace fixture {
unsigned hits{};
uint32_t seen_a{}, seen_b{};
void observed(SafetyHookContext& ctx) {
    ++hits;
    seen_a = uint32_t(ctx.rcx);
    seen_b = uint32_t(ctx.rdx);
}
bool calls(const char* stage, bool expect_hit) {
    const unsigned before = hits;
    const struct {uint32_t a, b, result;} cases[] = {
        {0, 0, 95}, {3, 7, 362}, {9, 2, 145}, {UINT32_MAX, 4, 135}
    };
    std::printf("%s results=", stage);
    for (const auto& c : cases) {
        const auto previous = hits;
        const auto got = owned_score(c.a, c.b);
        std::printf("%u ", got);
        if (got != c.result || hits - previous != unsigned(expect_hit) ||
            (expect_hit && (seen_a != c.a || seen_b != c.b))) {
            std::printf("FAIL input=%u,%u expected=%u delta=%u seen=%u,%u\n",
                c.a,c.b,c.result,hits-previous,seen_a,seen_b);
            return false;
        }
    }
    std::printf("callback_delta=%u total=%u\n", hits-before,hits);
    return true;
}
int lifecycle(bool forced) {
    if (!calls("before",false)) return 1;
    auto* target = reinterpret_cast<const uint8_t*>(&owned_score);
    uint8_t before[16];
    std::memcpy(before,target,sizeof(before));
    startup::diagnostic("fixture create target=%p\n", static_cast<const void*>(target));
    auto h = SafetyHookMid::create(owned_score, observed,
        forced ? SafetyHookMid::StartDisabled : SafetyHookMid::Default);
    if (!h) {
        std::printf("create failed mid=%u\n",unsigned(h.error().type));
        return 2;
    }
    auto& hook = *h;
    const auto saved = hook.original_bytes();
    if (!hook || hook.target() != target || saved.empty() || saved.size() > sizeof(before) ||
        std::memcmp(before,saved.data(),saved.size())) return 3;
    const auto restored = [&]{ return std::memcmp(target,saved.data(),saved.size()) == 0; };
    const auto active = [&]{ return hook.enabled() && !restored() &&
        (forced ? target[0] == 0xff && target[1] == 0x25 : target[0] == 0xe9); };
    std::printf("create ok saved_extent=%zu enabled=%u\n",saved.size(),unsigned(hook.enabled()));
    route::startupStatus("fixture_after_create");
    if (runtime_ready.load()) return 4;
    if (forced) {
        if (hook.enabled() || !restored() || !calls("prepared_disabled",false)) return 5;
        startup::diagnostic("fixture enabling\n");
        if (!hook.enable()) return 6;
    }
    if (!active() || !calls("active",true)) return 7;
    std::printf("active entry_form=%s saved_extent=%zu\n", forced ? "FF25" : "E9",saved.size());
    if (!hook.disable() || hook.enabled() || !restored() || !calls("disabled",false)) return 8;
    if (!hook.enable() || !active() || !calls("reenabled",true)) return 9;
    hook.reset();
    if (hook || !restored() || !calls("removed",false) || !calls("removed_again",false)) return 10;
    route::startupStatus("fixture_after_remove");
    if (runtime_ready.load() || hits != 8) return 11;
    std::puts("PASS callbacks=8 original_bytes_restored=1");
    return 0;
}
}
int wmain(int argc,wchar_t** argv) {
    if (argc != 3 || (wcscmp(argv[1],L"normal") && wcscmp(argv[1],L"forced"))) return 12;
    const auto file = CreateFileW(argv[2],GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,0,nullptr);
    if (file == INVALID_HANDLE_VALUE) return 13;
    output.store(file);
    int result = fixture::lifecycle(wcscmp(argv[1],L"forced") == 0);
    CloseHandle(output.exchange(INVALID_HANDLE_VALUE));
    if (result) std::printf("FAIL lifecycle check=%d\n",result);
    return result;
}
