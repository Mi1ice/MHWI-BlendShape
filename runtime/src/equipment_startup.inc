std::filesystem::path module_file(HMODULE module) {
    std::wstring name(32768, L'\0');
    const auto length = GetModuleFileNameW(module, name.data(), static_cast<DWORD>(name.size()));
    if (!length || length >= name.size()) return {};
    name.resize(length);
    return name;
}

bool load_equipment_files(HMODULE plugin_module) noexcept try {
    installed_equipment.native = module_file(nullptr).parent_path() / L"nativePC";
    try {
        mhwi::author::checkpoint("stock index");
        if (!mhwi::equipment::load_stock_sources(plugin_module, installed_equipment.packed, installed_equipment.extracted)) {
            log_author("stock index", "RCDATA 105", "missing or empty");
            return false;
        }
    } catch (const std::bad_alloc&) {
        log_author("stock index", "RCDATA 105", "allocation unavailable");
        return false;
    } catch (const std::runtime_error&) {
        log_author("stock index", "RCDATA 105", "invalid packed index");
        return false;
    }
    discover_installed_equipment();
    equipment_reader_ready.store(true);
    return true;
} catch (const mhwi::author::Limit& e) {
    log_author(e.stage, "catalogue", "budget exceeded", e.request, e.available);
    return false;
} catch (const std::bad_alloc&) {
    log_author("startup", "catalogue", "allocation unavailable");
    return false;
} catch (...) {
    log_author("startup", "catalogue", "catalogue not publishable");
    return false;
}
