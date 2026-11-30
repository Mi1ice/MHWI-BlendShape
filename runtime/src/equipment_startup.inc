std::filesystem::path module_file(HMODULE module) {
    std::wstring name(32768, L'\0');
    const auto length = GetModuleFileNameW(module, name.data(), static_cast<DWORD>(name.size()));
    if (!length || length >= name.size()) return {};
    name.resize(length);
    return name;
}

void load_equipment_files(HMODULE plugin_module) {
    installed_equipment.native = module_file(nullptr).parent_path() / L"nativePC";
    mhwi::equipment::load_stock_sources(plugin_module, installed_equipment.packed, installed_equipment.extracted);
    discover_installed_equipment();
}
