#define NOMINMAX
#include "ConfigFiles.hpp"
#include <objbase.h>
#include <json.hpp>
#include <regex>
#include <set>

namespace panel::config {
const char* message(Error error) {
    switch (error) {
    case Error::Path: return "配置路径不安全或与部位不符";
    case Error::Io: return "配置文件读写失败";
    case Error::Invalid: return "配置标识、模型或格式错误";
    case Error::Limit: return "配置超过容量限制";
    case Error::Conflict: return "配置文件已由外部修改";
    case Error::Capacity: return "待保存配置已满，本次编辑被拒绝";
    case Error::Stale: return "穿戴已变化";
    case Error::Rejected: return "操作未获接受";
    case Error::Unavailable: return "配置暂不可用";
    default: return "";
    }
}

namespace {
using Json = nlohmann::json;
namespace mapping = facial_expression::mapping;
constexpr auto equipmentFormat = "MHWI-BlendShape.Equipment";
constexpr auto preferenceFormat = "MHWI-BlendShape.Preferences";
constexpr std::pair<Rule, const char*> rules[] = {
    {Rule::BlinkLeft, "BlinkLeft"}, {Rule::BlinkRight, "BlinkRight"}, {Rule::LipOpen, "LipOpen"}
};

bool valid(const File& file) {
    if (file == preferences) return true;
    static const char* const slots[] = {"body", "arm", "wst", "helm", "leg"};
    static const std::regex path(R"(pl/[fm]_equip/([a-z0-9_-]+)/(body|arm|wst|helm|leg)/mod/([a-z0-9_-]+)\.mod3)");
    static const std::regex device("con|prn|aux|nul|com[0-9]|lpt[0-9]");
    std::smatch match;
    return file.part < std::size(slots) && file.model.size() < sizeof(MHWI_EquipmentInfo::model_path) &&
        std::regex_match(file.model, match, path) && match[2] == slots[file.part] &&
        !std::regex_match(match[1].str(), device) && !std::regex_match(match[3].str(), device);
}

void require(bool pass, Error error = Error::Invalid) {
    if (!pass) throw error;
}

// The DOM callback parser rescans the parent array at every object end.
// Check names and bounds in a SAX pass before normal DOM construction.
struct Structure : nlohmann::json_sax<Json> {
    size_t depth{}, objects{};
    std::vector<std::set<std::string>> members;

    bool start_object(size_t) override {
        require(++depth <= 8 && ++objects <= maxEntries + 1, Error::Limit);
        members.emplace_back();
        return true;
    }
    bool key(string_t& name) override { return members.back().insert(name).second; }
    bool end_object() override { members.pop_back(); --depth; return true; }
    bool start_array(size_t) override { require(++depth <= 8, Error::Limit); return true; }
    bool end_array() override { --depth; return true; }
    bool null() override { return true; }
    bool boolean(bool) override { return true; }
    bool number_integer(number_integer_t) override { return true; }
    bool number_unsigned(number_unsigned_t) override { return true; }
    bool number_float(number_float_t, const string_t&) override { return true; }
    bool string(string_t&) override { return true; }
    bool binary(binary_t&) override { return false; }
    bool parse_error(size_t, const std::string&, const Json::exception&) override { return false; }
};

Json parse(const std::string& bytes) {
    require(bytes.size() <= maxBytes, Error::Limit);
    require(bytes.find('\0') == std::string::npos);
    Structure structure;
    require(Json::sax_parse(bytes, &structure));
    return Json::parse(bytes);
}

Key target(const Json& item) {
    require(item.is_object() && item.size() == 3);
    const auto& mesh = item.at("mesh");
    auto key = item.at("key").get<std::string>();
    require(mesh.is_number_unsigned() && mesh.get<uint64_t>() < UINT32_MAX &&
            !key.empty() && key.find('\0') == std::string::npos);
    return {mesh.get<uint32_t>(), std::move(key)};
}

void readEquipment(const File& file, const Json& root, Equipment& data) {
    require(root.size() == 6 && root.at("format") == equipmentFormat && root.at("model") == file.model);
    const auto& manual = root.at("manual");
    const auto& bindings = root.at("bindings");
    require(manual.is_array() && bindings.is_array());
    require(manual.size() + bindings.size() <= maxEntries, Error::Limit);
    data.hideFaceHair = root.at("hideFaceHair").get<bool>();
    for (const auto& item : manual) {
        const auto& weight = item.at("weight");
        require(weight.is_number());
        const auto value = weight.get<double>();
        require(value >= 0 && value <= 1);
        require(data.manual.emplace(target(item), static_cast<float>(value)).second);
    }
    for (const auto& item : bindings) {
        auto key = target(item);
        const auto rule = std::ranges::find_if(rules, [&](auto pair) { return item.at("rule") == pair.second; });
        require(rule != std::end(rules));
        // The map enforces uniqueness across rules. Avoid a quadratic Profile scan.
        mapping::Profile profile;
        require(profile.Bind({{file.part, key.first, file.model, key.second}, rule->first, 1.}) ==
                mapping::BindResult::Added);
        require(data.bindings.emplace(std::move(key), rule->first).second);
    }
}
}

Error decode(const File& file, Bytes bytes, Document& result) {
    if (!valid(file)) return Error::Path;
    Document next;
    try {
        if (bytes) {
            const auto root = parse(*bytes);
            require(root.is_object() && root.at("version").is_number_unsigned() && root.at("version") == 1);
            if (file == preferences) {
                require(root.size() == 3 && root.at("format") == preferenceFormat);
                next.automatic = root.at("automatic").get<bool>();
            } else readEquipment(file, root, next.equipment);
        } else next.automatic = file == preferences;
    } catch (Error error) { return error; }
      catch (const Json::exception&) { return Error::Invalid; }
    next.original = std::move(bytes);
    result = std::move(next);
    return Error::None;
}

Error encode(const File& file, const Document& value, std::string& bytes) {
    Json root = {{"version", 1}};
    if (file == preferences) {
        root["format"] = preferenceFormat;
        root["automatic"] = value.automatic;
    } else {
        const auto& data = value.equipment;
        if (data.manual.size() + data.bindings.size() > maxEntries) return Error::Limit;
        root["format"] = equipmentFormat;
        root["model"] = file.model;
        root["hideFaceHair"] = data.hideFaceHair;
        auto& manual = root["manual"] = Json::array();
        auto& bindings = root["bindings"] = Json::array();
        for (const auto& [key, weight] : data.manual)
            manual.push_back({{"mesh", key.first}, {"key", key.second}, {"weight", weight}});
        for (const auto& [key, rule] : data.bindings) {
            const auto it = std::ranges::find_if(rules, [&](auto pair) { return pair.first == rule; });
            if (it == std::end(rules)) return Error::Invalid;
            bindings.push_back({{"mesh", key.first}, {"key", key.second}, {"rule", it->second}});
        }
    }
    try { bytes = root.dump(); }
    catch (const Json::exception&) { return Error::Invalid; }
    // Check the actual escaped, float-precise representation before accepting an edit.
    Document check;
    return decode(file, bytes, check);
}

namespace {
struct Handle {
    HANDLE value{INVALID_HANDLE_VALUE};
    Handle() = default;
    Handle(const Handle&) = delete;
    bool close() {
        return value == INVALID_HANDLE_VALUE || CloseHandle(std::exchange(value, INVALID_HANDLE_VALUE));
    }
    ~Handle() { close(); }
};

// Pin the directory chain below the trusted executable directory, without
// following junctions or allowing another writer to retarget a component.
struct Location {
    fs::path path;
    Handle parents[6]; // nativePC/pl/f_equip/<set>/<part>/mod
    bool missing{};

    Error open(const fs::path& game, const File& file, bool create) {
        if (!game.is_absolute() || !valid(file)) return Error::Path;
        const auto relative = file == preferences ? fs::path("nativePC/plugins/MHWI-BlendShape-Panel.json")
            : (fs::path("nativePC") / file.model).replace_extension(".json");
        path = game / relative;
        auto current = game;
        size_t i = 0;
        for (const auto& component : relative.parent_path()) {
            current /= component;
            auto& handle = parents[i++].value;
            auto openParent = [&] {
                return CreateFileW(current.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ, nullptr,
                    OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
            };
            handle = openParent();
            if (handle == INVALID_HANDLE_VALUE) {
                if (GetLastError() != ERROR_FILE_NOT_FOUND) return Error::Io;
                if (!create) { missing = true; return Error::None; }
                if (!CreateDirectoryW(current.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS)
                    return Error::Io;
                handle = openParent();
                if (handle == INVALID_HANDLE_VALUE) return Error::Io;
            }
            BY_HANDLE_FILE_INFORMATION info{};
            if (!GetFileInformationByHandle(handle, &info)) return Error::Io;
            if ((info.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) !=
                FILE_ATTRIBUTE_DIRECTORY) return Error::Path;
        }
        return Error::None;
    }

    Error read(Bytes& bytes) const {
        if (missing) return Error::None;
        Handle input;
        input.value = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                                  FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (input.value == INVALID_HANDLE_VALUE)
            return GetLastError() == ERROR_FILE_NOT_FOUND ? Error::None : Error::Io;
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(input.value, &info)) return Error::Io;
        if ((info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ||
            info.nNumberOfLinks != 1) return Error::Path;
        if (info.nFileSizeHigh || info.nFileSizeLow > maxBytes) return Error::Limit;
        bytes.emplace(info.nFileSizeLow, '\0');
        DWORD count{};
        if (!ReadFile(input.value, bytes->data(), info.nFileSizeLow, &count, nullptr) ||
            count != info.nFileSizeLow) return Error::Io;
        return Error::None;
    }
};
}

Error Files::load(const File& file, Document& result) const {
    Location location;
    auto error = location.open(game, file, false);
    Bytes bytes;
    if (error == Error::None) error = location.read(bytes);
    return error == Error::None ? decode(file, std::move(bytes), result) : error;
}

Error Files::save(const File& file, const Bytes& original, const std::string& bytes) const {
    Document check;
    const auto validation = decode(file, bytes, check);
    if (validation != Error::None) return validation;
    Location location;
    const auto error = location.open(game, file, true);
    if (error != Error::None) return error;
    GUID guid{};
    wchar_t id[40]{};
    if (FAILED(CoCreateGuid(&guid)) || !StringFromGUID2(guid, id, 40)) return Error::Io;
    const auto temp = location.path.parent_path() / (std::wstring(id) + L".tmp");
    Handle output;
    output.value = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (output.value == INVALID_HANDLE_VALUE) return Error::Io;
    DWORD count{};
    const bool written = WriteFile(output.value, bytes.data(), static_cast<DWORD>(bytes.size()), &count, nullptr)
        && count == bytes.size() && FlushFileBuffers(output.value);
    const bool closed = output.close();
    Error result = Error::Io;
    if (written && closed) {
        Bytes current;
        result = location.read(current);
        if (result == Error::None) {
            if (current != original) result = Error::Conflict;
            else if (publish(temp.c_str(), location.path.c_str(),
                             MOVEFILE_WRITE_THROUGH | (original ? MOVEFILE_REPLACE_EXISTING : 0)))
                return Error::None;
            else {
                const auto code = GetLastError();
                result = code == ERROR_ALREADY_EXISTS || code == ERROR_FILE_EXISTS ? Error::Conflict : Error::Io;
            }
        }
    }
    DeleteFileW(temp.c_str());
    return result;
}
}
