#pragma once
#include "equipment_shape_file.h"
#include "../include/equipment_api.h"

namespace mhwi::equipment {

struct EquipmentFileError {
    std::string path;
    uint32_t status;
    std::vector<TargetId> targets{};
    std::string reason{};
};

inline unsigned missing_mesh_status(const std::vector<EquipmentFileError>& errors, const TargetId& id) {
    const TargetId directory{id.first.substr(0, id.first.rfind('/') + 1), id.second};
    unsigned status = MHWI_DATA_UNCONFIGURED;
    for (const auto& error : errors) {
        for (const auto& target : error.targets) {
            if (target != id && target != directory) continue;
            if (error.status == MHWI_DATA_INVALID) return error.status;
            status = (std::max)(status, error.status);
        }
    }
    return status;
}

struct InstalledShape {
    std::filesystem::path file;
    Submesh data;
};

// Resolve every claim in the directory before publishing any of its draw targets.
struct EquipmentInstallation {
    std::map<TargetId, InstalledShape> shapes;
    std::vector<EquipmentFileError> errors;

    void read_directory(const ModelSource& source, const std::filesystem::path& directory) {
        namespace fs = std::filesystem;
        std::error_code ec;
        std::set<fs::path> files;
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec))
            if (!_wcsicmp(it->path().extension().c_str(), L".mhwishape")) files.insert(it->path());
        if (ec && ec != std::errc::no_such_file_or_directory)
            errors.push_back({directory.u8string(), MHWI_DATA_UNREADABLE, {}, ec.message()});

        std::map<TargetId, std::vector<fs::path>> claims;
        std::map<std::string, std::set<TargetId>> conflicts;
        for (const auto& file : files) {
            TargetId id{"", UINT_MAX};
            std::ifstream input(file);
            try {
                if (!input) throw std::runtime_error("cannot open shape file");
                auto target = read_submesh(input, file, source, id);
                claims[id].push_back(file);
                shapes.try_emplace(id, InstalledShape{file, std::move(target)});
            } catch (const AmbiguousModels& e) {
                for (const auto& match : e.targets) {
                    claims[match].push_back(file);
                    conflicts[match.first].insert(match);
                    conflicts[file.u8string()].insert(match);
                }
            } catch (const UnmatchedModels& e) {
                if (!e.unreadable.empty()) errors.push_back({file.u8string(), MHWI_DATA_UNREADABLE, e.unreadable, e.what()});
                if (!e.mismatches.empty()) errors.push_back({file.u8string(), MHWI_DATA_BASE_MISMATCH, e.mismatches, e.what()});
            } catch (const fs::filesystem_error& e) {
                errors.push_back({file.u8string(), MHWI_DATA_UNREADABLE, {id}, e.what()});
            } catch (const std::runtime_error& e) {
                const std::string reason = e.what();
                const unsigned status = input.bad() || reason.rfind("cannot ", 0) == 0 ? MHWI_DATA_UNREADABLE :
                    reason.rfind("base_mismatch:", 0) == 0 ? MHWI_DATA_BASE_MISMATCH : MHWI_DATA_INVALID;
                errors.push_back({file.u8string(), status, {id}, reason});
            }
        }
        for (const auto& [id, paths] : claims) {
            if (paths.size() < 2) continue;
            shapes.erase(id);
            conflicts[id.first].insert(id);
            for (const auto& file : paths) conflicts[file.u8string()].insert(id);
        }
        for (const auto& [path, targets] : conflicts)
            errors.push_back({path, MHWI_DATA_INVALID, {targets.begin(), targets.end()}, "conflicting models or shape files"});
    }

    void discover(const ModelSource& source) {
        namespace fs = std::filesystem;
        for (const auto* sex : {L"f_equip", L"m_equip"}) {
            const auto root = source.native / L"pl" / sex;
            std::error_code ec;
            for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code entry_error;
                if (!it->is_directory(entry_error)) {
                    if (entry_error) errors.push_back({it->path().u8string(), MHWI_DATA_UNREADABLE});
                    continue;
                }
                for (const auto* part : {L"helm", L"body", L"arm", L"wst", L"leg"}) {
                    const auto dir = it->path() / part / L"mod";
                    if (!directory_slot(resource_directory(dir, source.native)).empty()) read_directory(source, dir);
                }
            }
            if (ec && ec != std::errc::no_such_file_or_directory)
                errors.push_back({root.u8string(), MHWI_DATA_UNREADABLE, {}, ec.message()});
        }
    }
};
}
