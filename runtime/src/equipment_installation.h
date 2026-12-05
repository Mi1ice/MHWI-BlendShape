#pragma once
#include "equipment_shape_file.h"
#include "utf8_prefix.h"
#include <list>
#include "../include/equipment_api.h"

namespace mhwi::equipment {

struct EquipmentFileError {
    author::Charge storage;
    EquipmentFileError(std::string name, uint32_t code, std::vector<TargetId> ids = {}, std::string detail = {})
        : path(std::move(name)), status(code), targets(std::move(ids)), reason(std::move(detail)) {
        // Include the node, fixed diagnostic text and space for an attributed sibling filename.
        size_t bytes = 2048 + 2*(path.capacity()+1) + reason.capacity();
        for (const auto& id : targets) bytes += sizeof(TargetId) + id.first.capacity()+1;
        storage.add(bytes, "error records");
        storage.publish();
        mhwi::sanitize_utf8(reason.data(),reason.size());
        reason.reserve(256);
    }
    std::string path;
    uint32_t status{};
    std::vector<TargetId> targets{};
    std::string reason{};
    const char* stage{};
    uint64_t requested{}, available{};
};

using FileErrors = std::list<EquipmentFileError>;

inline unsigned missing_mesh_status(const FileErrors& errors, const TargetId& id) {
    const TargetId directory{id.first.substr(0, id.first.rfind('/') + 1), id.second};
    unsigned status = MHWI_DATA_UNCONFIGURED;
    for (const auto& error : errors) {
        for (const auto& target : error.targets) {
            const bool entire_directory = target.second == UINT_MAX && target.first == directory.first;
            if (target != id && target != directory && !entire_directory) continue;
            if (error.status == MHWI_DATA_INVALID) return error.status;
            status = (std::max)(status, error.status);
        }
    }
    return status;
}

inline size_t registration_bytes(const std::filesystem::path& file, const std::string& model) {
    // Map node, Preview, duplicated Geometry, list node allowance, UTF-16 path and UTF-8 label.
    return 1536 + author::multiply(file.native().size()+1, 8) + 2*(model.size()+1);
}

struct InstalledShape {
    author::Charge registration, charge;
    std::filesystem::path file;
    Submesh data;
};

// Resolve every claim in the directory before publishing any of its draw targets.
struct PathOrder {
    bool operator()(const std::filesystem::path& a, const std::filesystem::path& b) const noexcept {
        const int order = CompareStringOrdinal(a.c_str(), -1, b.c_str(), -1, TRUE);
        return order == CSTR_EQUAL ? a.native() < b.native() : order == CSTR_LESS_THAN;
    }
};

struct EquipmentInstallation {
    std::map<TargetId, InstalledShape> shapes;
    FileErrors errors;

    template<class Publish, class Undo>
    void read_directory(const ModelSource& source, const std::filesystem::path& directory, Publish& publish, Undo& undo) {
        namespace fs = std::filesystem;
        std::error_code ec;
        author::Charge listing;
        struct Claim {
            FileErrors receipt;
            std::string directory_target;
            uint64_t fingerprint{};
            bool valid{}, incomplete{};
        };
        std::map<fs::path, Claim, PathOrder> files;
        for (fs::directory_iterator it(directory, ec), end; !ec && it != end; it.increment(ec)) {
            if (_wcsicmp(it->path().extension().c_str(), L".mhwishape")) continue;
            listing.add(1024 + author::multiply(it->path().native().size()+1, 24), "directory paths");
            auto& claim = files[it->path()];
            claim.directory_target = resource_directory(directory, source.native) + "/";
            claim.receipt.emplace_back(it->path().u8string(), MHWI_DATA_UNREADABLE,
                                       std::vector<TargetId>{{"", UINT_MAX}});
        }
        if (ec && ec != std::errc::no_such_file_or_directory) {
            errors.emplace_back(directory.u8string(), MHWI_DATA_UNREADABLE,
                                std::vector<TargetId>{{resource_directory(directory, source.native)+"/",UINT_MAX}}, ec.message());
            return;
        }
        if (files.empty()) return;
        std::vector<const TargetId*> uncertain;
        uncertain.reserve(files.size());

        std::map<TargetId, std::vector<fs::path>> claims;
        std::map<std::string, std::set<TargetId>> conflicts;
        for (auto& [file, claim] : files) {
            auto& fallback = claim.receipt.front();
            auto& id = fallback.targets.front();
            std::ifstream input;
            try {
                input = open_shape(file, &id.second);
                if (!input) throw std::runtime_error("cannot open shape file");
                author::Charge probe;
                read_submesh(input, file, source, id, {}, &probe, &claim.fingerprint);
                author::checkpoint("claim");
                claims[id].push_back(file);
                claim.valid = true;
            } catch (const author::Limit& e) {
                claim.incomplete = true;
                fallback.status = MHWI_DATA_INVALID;
                fallback.stage = e.stage;
                fallback.requested = e.request;
                fallback.available = e.available;
            } catch (const std::bad_alloc&) {
                claim.incomplete = true;
                fallback.stage = "allocation during validation";
            } catch (const AmbiguousModels& e) {
                for (const auto& match : e.claims->targets) {
                    listing.add(640 + author::multiply(match.first.size()+file.native().size()+2, 16), "model claims");
                    claims[match].push_back(file);
                    conflicts[match.first].insert(match);
                    conflicts[file.u8string()].insert(match);
                }
            } catch (const UnmatchedModels& e) {
                if (!e.claims->unreadable.empty()) errors.push_back({file.u8string(), MHWI_DATA_UNREADABLE, e.claims->unreadable, e.what()});
                if (!e.claims->targets.empty()) errors.push_back({file.u8string(), MHWI_DATA_BASE_MISMATCH, e.claims->targets, e.what()});
            } catch (const fs::filesystem_error& e) {
                fallback.stage = "file read";
                fallback.reason.assign(e.what(), mhwi::utf8_prefix(e.what(), 255));
            } catch (const std::runtime_error& e) {
                const std::string_view reason = e.what();
                fallback.status = input.bad() || reason.rfind("cannot ", 0) == 0 ? MHWI_DATA_UNREADABLE :
                    reason.rfind("base_mismatch:", 0) == 0 ? MHWI_DATA_BASE_MISMATCH : MHWI_DATA_INVALID;
                fallback.stage = fallback.status == MHWI_DATA_INVALID ? "format" : "pairing or read";
                fallback.reason.assign(reason.data(), mhwi::utf8_prefix(reason, 255));
            }
            if (fallback.stage) {
                mhwi::sanitize_utf8(fallback.reason.data(),fallback.reason.size());
                try {
                    author::checkpoint("error registration");
                } catch (const std::bad_alloc&) {
                    fallback.status = MHWI_DATA_UNREADABLE;
                    fallback.stage = "error registration allocation";
                }
            }
            if (claim.incomplete) {
                if (id.first.empty()) id.first.swap(claim.directory_target);
                uncertain.push_back(&id);
            }
            if (fallback.stage) errors.splice(errors.end(), claim.receipt);
        }
        for (const auto& [id, paths] : claims) {
            if (paths.size() < 2) continue;
            conflicts[id.first].insert(id);
            for (const auto& file : paths) conflicts[file.u8string()].insert(id);
        }
        for (const auto& [path, targets] : conflicts)
            errors.push_back({path, MHWI_DATA_INVALID, {targets.begin(), targets.end()}, "conflicting models or shape files"});

        // Claims are complete before R is consulted. Only one dense candidate uses T at a time.
        // Publication is private until startup completes. If the directory changes
        // during this pass, undo only its successful targets in reverse registration order.
        struct Batch {
            Undo& undo;
            std::vector<const TargetId*> ids;
            ~Batch() { for (auto it=ids.rbegin(); it!=ids.rend(); ++it) undo(**it); }
        } batch{undo, {}};
        batch.ids.reserve(files.size());
        for (auto& [file, claim] : files) {
            if (!claim.valid) continue;
            auto& fallback = claim.receipt.front();
            const auto& expected = fallback.targets.front();
            const auto claim_it = claims.find(expected);
            if (claim_it->second.size() != 1) continue;
            const bool unresolved = std::any_of(uncertain.begin(), uncertain.end(), [&](const TargetId* target) {
                const auto& other = *target;
                return other.second == UINT_MAX || (other.second == expected.second &&
                    (other.first.empty() || other.first.back() == '/' || other.first == expected.first));
            });
            if (unresolved) {
                fallback.stage = "unresolved directory claim";
                continue;
            }
            const char* allocation_stage = "allocation during preparation";
            bool verified = false;
            try {
                author::checkpoint("reopen");
                auto input = open_shape(file);
                if (!input) throw std::runtime_error("cannot reopen shape");
                TargetId id;
                author::Charge charge;
                uint64_t fingerprint{};
                auto target = read_submesh(input, file, source, id, {}, &charge, &fingerprint);
                if (id != expected || fingerprint != claim.fingerprint)
                    throw std::runtime_error("changed directory claim");
                verified = true;
                author::Charge registration;
                registration.add(registration_bytes(file, id.first), "registration metadata");
                registration.publish();
                charge.publish();
                allocation_stage = "registration allocation";
                publish(file, target, id, charge, registration);
                batch.ids.push_back(&claim_it->first);
                claim.receipt.clear();
            } catch (const author::Limit& e) {
                fallback.status = MHWI_DATA_INVALID;
                fallback.stage = e.stage;
                fallback.requested = e.request;
                fallback.available = e.available;
            } catch (const std::bad_alloc&) {
                fallback.stage = allocation_stage;
            } catch (const std::runtime_error&) {
                verified = false;
                fallback.stage = "directory changed during validation";
            }
            if (!verified && fallback.stage) {
                // A failed re-read cannot establish the previous ordinal or uniqueness.
                fallback.targets.front().first.swap(claim.directory_target);
                fallback.targets.front().second = UINT_MAX;
                errors.splice(errors.end(), claim.receipt);
                return;
            }
        }
        for (auto& entry : files) {
            auto& receipt = entry.second.receipt;
            if (!receipt.empty() && receipt.front().stage) errors.splice(errors.end(), receipt);
        }
        batch.ids.clear();
    }

    void collect(const std::filesystem::path& file, Submesh& target, const TargetId& id,
                 author::Charge& charge, author::Charge& registration) {
        InstalledShape item;
        item.file = file;
        item.data = std::move(target);
        item.charge.swap(charge);
        item.registration.swap(registration);
        if (!shapes.try_emplace(id, std::move(item)).second)
            throw std::runtime_error("duplicate registration");
    }
    void read_directory(const ModelSource& source, const std::filesystem::path& directory) {
        auto publish = [&](auto&... args) { collect(args...); };
        auto undo = [&](const TargetId& id) { shapes.erase(id); };
        read_directory(source, directory, publish, undo);
    }

    template<class Publish, class Undo>
    void discover(const ModelSource& source, Publish publish, Undo undo) {
        namespace fs = std::filesystem;
        author::Charge directory_bytes;
        std::map<fs::path, FileErrors, PathOrder> directories;
        for (const auto* sex : {L"f_equip", L"m_equip"}) {
            const auto root = source.native / L"pl" / sex;
            std::error_code ec;
            for (fs::directory_iterator it(root, ec), end; !ec && it != end; it.increment(ec)) {
                std::error_code entry_error;
                if (!it->is_directory(entry_error)) {
                    if (entry_error) errors.push_back({it->path().u8string(), MHWI_DATA_UNREADABLE});
                    continue;
                }
                for (const auto* part : {L"arm", L"body", L"helm", L"leg", L"wst"}) {
                    const auto dir = it->path() / part / L"mod";
                    if (directory_slot(resource_directory(dir, source.native)).empty()) continue;
                    std::error_code exists_error;
                    if (!fs::exists(dir, exists_error) && !exists_error) continue;
                    directory_bytes.add(192 + author::multiply(dir.native().size()+1, 4), "equipment directories");
                    directories[dir].emplace_back(dir.u8string(), MHWI_DATA_UNREADABLE,
                        std::vector<TargetId>{{resource_directory(dir, source.native)+"/",UINT_MAX}});
                }
            }
            if (ec && ec != std::errc::no_such_file_or_directory)
                errors.push_back({root.u8string(), MHWI_DATA_UNREADABLE, {}, ec.message()});
        }
        for (auto& [dir, emergency] : directories) {
            auto& fallback = emergency.front();
            try {
                read_directory(source, dir, publish, undo);
            } catch (const std::bad_alloc&) {
                fallback.stage = "directory allocation";
                errors.splice(errors.end(), emergency);
            } catch (const author::Limit& e) {
                fallback.status = MHWI_DATA_INVALID;
                fallback.stage = e.stage;
                fallback.requested = e.request;
                fallback.available = e.available;
                errors.splice(errors.end(), emergency);
            }
            emergency.clear();
        }
    }
    void discover(const ModelSource& source) {
        discover(source, [&](auto&... args) { collect(args...); }, [&](const TargetId& id) { shapes.erase(id); });
    }
};
}
