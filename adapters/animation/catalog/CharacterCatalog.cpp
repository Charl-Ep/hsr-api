#include "CatalogSchema.hpp"
#include "CatalogDisplay.hpp"
#include <hksr/unity/AssetLeases.hpp>

namespace hksr::api::detail {
TextInput CatalogSchema::ReadTextLanguage() {
    TextInput output;
    Scope scope(*this);
    try {
        output.value = Text(scope.Keep(Call(Static("TextmapExcelTable", "GetLanguage", "System.String"))));
        Require(!output.value.empty(), "official text language not ready");
        output.available = true;
    } catch (const std::exception& error) {
        output.error = error.what();
    }
    return output;
}
CharacterDisplayName CatalogSchema::ReadCharacterDisplayName(CharacterNameKind kind, std::uint32_t id) {
    CharacterDisplayName output;
    CatalogDisplay display(*this);
    auto read = [](TextInput& field, const auto& body) {
        try {
            field.value = body();
            field.available = true;
        } catch (const std::exception& error) {
            field.error = error.what();
        }
    };
    switch (kind) {
    case CharacterNameKind::Npc:
        read(output.name, [&] { return display.NpcName(id); });
        break;
    case CharacterNameKind::Player:
        read(output.name, [&] { return display.Name(id); });
        read(output.path_name, [&] { return display.PathName(id); });
        read(output.default_skin_name, [&] { return display.DefaultSkinName(id); });
        break;
    case CharacterNameKind::Skin:
        read(output.name, [&] { return display.SkinName(id); });
        break;
    case CharacterNameKind::Monster:
        read(output.name, [&] { return display.MonsterName(id); });
        break;
    default:
        output.name.error = "unknown character display identity kind";
        break;
    }
    return output;
}
CatalogBatch<PlayerCatalogRow> CatalogSchema::Players() {
    CatalogBatch<PlayerCatalogRow> output;
    Scope scope(*this);
    try {
        auto list = scope.Keep(Call(
            Static("AdventurePlayerCommonWrap", "GetAllWrapData",
                   "System.Collections.Generic.List<RPG.GameCore.IAdventurePlayerCommonRowWrap>", {"System.Boolean"}),
            false));
        auto access = ManagedReferenceList(
            ResolveReferenceListMethods(metadata.ReadObjectType(list), "RPG.GameCore.IAdventurePlayerCommonRowWrap"));
        auto count = access.Count(list);
        Require(count.read.returned && count.value >= 0, "player wrapper count unavailable");
        output.declared_count = count.value;
        for (int i = 0; i < count.value; ++i) {
            ++output.visited_count;
            try {
                auto item = access.Item(list, i);
                Require(item.call.returned && item.object, "player wrapper missing");
                const auto type = metadata.ReadObjectType(item.object);
                PlayerCatalogRow row;
                auto number = [&](const char* name, std::uint32_t& value) {
                    Require(native::Call(Instance(type, name, "System.UInt32"), &value, item.object).returned,
                            "wrapper ID getter failed");
                };
                number("get_ID", row.id);
                number("get_AvatarID", row.avatar);
                number("get_EnhancedID", row.enhanced);
                number("get_DevSkinID", row.skin);
                auto string = [&](const char* name) {
                    auto value = Call(Instance(type, name, "System.String"), item.object);
                    Require(value.call.returned, "wrapper path getter failed");
                    Scope string_scope(*this);
                    if (value.object)
                        string_scope.Keep(value);
                    return Text(value.object);
                };
                row.character_config = string("get_PlayerJsonPath");
                row.prefab = string("get_PlayerPrefabPath");
                output.rows.push_back(std::move(row));
            } catch (const std::exception& error) {
                output.issues.push_back({i, "player wrapper", error.what()});
            }
        }
        output.enumerated = true;
    } catch (const std::exception& error) {
        output.issues.push_back({-1, "GetAllWrapData", error.what()});
    }
    return output;
}
CharacterCatalog CatalogSchema::ReadCharacters() {
    CharacterCatalog output;
    CatalogDisplay display(*this);
    this->Table(output.npcs, "NPCDataExcelTable", "RPG.GameCore.NPCDataRow", [&](void* row, const auto& fields) {
        NpcCatalogRow out{Read<std::uint32_t>(row, Field(fields, "ID", "System.UInt32")),
                          this->String(row, fields, "JsonPath"), this->String(row, fields, "ConfigEntityPath")};
        if (std::any_of(fields.begin(), fields.end(), [](const auto& field) {
                return field.name == "DefaultNPCName" && field.type == "RPG.Client.TextID";
            })) {
            try {
                out.name = display.Localize(row, fields, "DefaultNPCName");
            } catch (const std::exception& error) {
                output.npcs.issues.push_back({-1, "NPC display name", error.what()});
            }
        }
        return out;
    });
    output.players = this->Players();
    std::map<std::uint32_t, std::string> initial_skins;
    this->Table(output.avatars, "AvatarExcelTable", "RPG.GameCore.AvatarRow", [&](void* row, const auto& fields) {
        AvatarCatalogRow out{Read<std::uint32_t>(row, Field(fields, "AvatarID", "System.UInt32")),
                             this->String(row, fields, "JsonPath"),
                             this->String(row, fields, "DefaultAvatarModelPath")};
        if (!initial_skins.count(out.avatar) &&
            std::any_of(output.players.rows.begin(), output.players.rows.end(),
                        [&](const auto& player) { return player.avatar == out.avatar; }) &&
            std::any_of(fields.begin(), fields.end(), [](const auto& field) {
                return field.name == "AvatarInitialSkinName" && field.type == "RPG.Client.TextID";
            })) {
            try {
                initial_skins.emplace(out.avatar, display.Localize(row, fields, "AvatarInitialSkinName"));
            } catch (const std::exception& error) {
                output.players.issues.push_back({-1, "player display default skin", error.what()});
            }
        }
        return out;
    });
    struct Names {
        std::uint32_t role = 0;
        CharacterGender gender = CharacterGender::Unspecified;
        std::string name, path, skin;
    };
    std::map<std::uint32_t, Names> names;
    for (auto& player : output.players.rows) {
        auto found = names.find(player.avatar);
        if (found == names.end()) {
            Names value;
            auto read = [&](const char* operation, auto body) {
                try {
                    body();
                } catch (const std::exception& error) {
                    output.players.issues.push_back({-1, operation, error.what()});
                }
            };
            read("player display RoleID", [&] { value.role = display.Role(player.avatar); });
            read("player display gender", [&] { value.gender = display.Gender(player.avatar); });
            read("player display name", [&] { value.name = display.Name(player.avatar); });
            read("player display path", [&] { value.path = display.PathName(player.avatar); });
            const auto skin = initial_skins.find(player.avatar);
            if (skin != initial_skins.end())
                value.skin = skin->second;
            found = names.emplace(player.avatar, std::move(value)).first;
        }
        player.role = found->second.role;
        player.gender = found->second.gender;
        player.name = found->second.name;
        player.path_name = found->second.path;
        player.default_skin_name = found->second.skin;
    }
    auto ensure_loaded = [&](const char* table) {
        try {
            bool loaded = true;
            const auto check = Static(table, "IsDataLoaded", "System.Boolean");
            if (native::Call(check, &loaded).returned && !loaded)
                (void)native::CallVoid(Static(table, "LoadData", "System.Void"));
        } catch (const std::exception&) {
        }
    };
    std::map<std::uint32_t, std::string> monster_camps;
    {
        struct CampRow {
            std::uint32_t id = 0;
            std::string name;
        };
        CatalogBatch<CampRow> camps;
        ensure_loaded("CharacterCampConfigExcelTable");
        this->Table(camps, "CharacterCampConfigExcelTable", "RPG.GameCore.CharacterCampConfigRow",
                    [&](void* row, const auto& fields) {
                        CampRow out;
                        if (std::any_of(fields.begin(), fields.end(), [](const auto& field) {
                                return field.name == "ID" && field.type == "System.UInt32";
                            }))
                            out.id = Read<std::uint32_t>(row, Field(fields, "ID", "System.UInt32"));
                        else
                            out.id = static_cast<std::uint32_t>(
                                Read<std::int32_t>(row, Field(fields, "ID", "System.Int32")));
                        if (std::any_of(fields.begin(), fields.end(), [](const auto& field) {
                                return field.name == "Name" && field.type == "RPG.Client.TextID";
                            })) {
                            try {
                                out.name = display.Localize(row, fields, "Name");
                            } catch (const std::exception&) {
                            }
                        }
                        return out;
                    });
        for (auto& camp : camps.rows)
            if (camp.id != 0 && !camp.name.empty())
                monster_camps.emplace(camp.id, std::move(camp.name));
    }
    ensure_loaded("MonsterTemplateExcelTable");
    this->Table(output.monsters, "MonsterTemplateExcelTable", "RPG.GameCore.MonsterTemplateRow",
                [&](void* row, const auto& fields) {
                    MonsterCatalogRow out;
                    out.id = Read<std::uint32_t>(row, Field(fields, "MonsterTemplateID", "System.UInt32"));
                    out.group_id = Read<std::uint32_t>(row, Field(fields, "TemplateGroupID", "System.UInt32"));
                    out.camp_id = Read<std::uint32_t>(row, Field(fields, "MonsterCampID", "System.UInt32"));
                    out.atlas_sort = Read<std::int32_t>(row, Field(fields, "AtlasSortID", "System.Int32"));
                    const auto rank_raw = Read<std::int32_t>(row, Field(fields, "Rank", "RPG.GameCore.MonsterRank"));
                    out.rank = (rank_raw >= 1 && rank_raw <= 5) ? static_cast<MonsterRank>(rank_raw)
                                                                : MonsterRank::Unknown;
                    out.character_config = this->String(row, fields, "JsonConfig");
                    out.prefab = this->String(row, fields, "PrefabPath");
                    out.manikin_prefab = this->String(row, fields, "ManikinPrefabPath");
                    out.manikin_config = this->String(row, fields, "ManikinConfigPath");
                    if (const auto camp_it = monster_camps.find(out.camp_id); camp_it != monster_camps.end())
                        out.camp_name = camp_it->second;
                    if (std::any_of(fields.begin(), fields.end(), [](const auto& field) {
                            return field.name == "MonsterName" && field.type == "RPG.Client.TextID";
                        })) {
                        try {
                            out.name = display.Localize(row, fields, "MonsterName");
                        } catch (const std::exception& error) {
                            output.monsters.issues.push_back({-1, "monster display name", error.what()});
                        }
                    }
                    try {
                        auto* npc_list = Read<void*>(row, Field(fields, "NPCMonsterList", "System.UInt32[]"));
                        if (npc_list) {
                            Scope list_scope(*this);
                            list_scope.Keep({{true, 0}, npc_list});
                            const auto len = this->arrays.Length(npc_list);
                            if (len.read.returned && len.value > 0) {
                                out.npc_monsters.reserve(static_cast<std::size_t>(len.value));
                                for (int i = 0; i < len.value; ++i) {
                                    Scope item_scope(*this);
                                    auto* item = item_scope.Keep(this->arrays.Get(npc_list, i));
                                    out.npc_monsters.push_back(Read<std::uint32_t>(
                                        item, Field(this->metadata.ReadObjectFields(item), "m_value", "System.UInt32")));
                                }
                            }
                        }
                    } catch (const std::exception&) {
                    }
                    return out;
                });
    return output;
}
TextInput CatalogSchema::ReadAdventureIdentity(const std::string& path) {
    TextInput output;
    Scope scope(*this);
    try {
        auto config = this->Config("AdventureCharacterConfig", path, scope);
        output.value = this->String(config, this->metadata.ReadObjectFields(config), "FreeStyleCharacterID");
        output.available = true;
    } catch (const std::exception& error) {
        output.error = error.what();
    }
    return output;
}
AdventureExpressionSources CatalogSchema::ReadAdventureExpressionSources(const std::string& path) {
    AdventureExpressionSources output;
    output.path = path;
    Scope scope(*this);
    try {
        auto config = this->Config("AdventureCharacterConfig", path, scope);
        const auto fields = this->metadata.ReadObjectFields(config);
        auto read_text = [&](TextInput& target, const char* name) {
            try {
                target.value = this->String(config, fields, name);
                target.available = true;
            } catch (const std::exception& error) {
                target.error = error.what();
                output.issues.push_back({-1, name, error.what()});
            }
        };
        read_text(output.talk_emotion_asset, "TalkEmotionAssetPath");
        read_text(output.emotion_clip_config_asset, "EmotionClipConfigPath");
        if (!output.emotion_clip_config_asset.available || output.emotion_clip_config_asset.value.empty())
            return output;
        AssetLeases leases(this->references);
        AssetLeaseId lease_id = 0;
        struct LeaseGuard {
            AssetLeases& owner;
            AssetLeaseId& id;
            ~LeaseGuard() {
                if (id && owner.Release(id).complete) {
                    owner.Forget(id);
                    id = 0;
                }
            }
        } lease_guard{leases, lease_id};
        auto* clip_config_path = scope.Keep(this->objects.NewStringUtf8(output.emotion_clip_config_asset.value.c_str()));
        auto* clip_config_type = scope.Keep(this->objects.ManagedType("RPG.Client", "AvatarEmotionClipConfig"));
        lease_id = leases.Acquire(clip_config_path, clip_config_type, false);
        Require(leases.Status(lease_id).ready && leases.Object(lease_id),
                "AvatarEmotionClipConfig asset lease unavailable");
        auto* clip_config = leases.Object(lease_id);
        const auto clip_config_fields = this->metadata.ReadObjectFields(clip_config);
        auto* emotion_enum_type = scope.Keep(this->objects.ManagedType("RPG.GameCore", "EmotionID"));
        const auto enum_to_object = this->methods.Resolve("System", "Enum", "ToObject", "System.Object",
                                                          {"System.Type", "System.Int32"}, MethodKind::Static);
        const auto enum_name = this->methods.Resolve("System", "Enum", "GetName", "System.String",
                                                     {"System.Type", "System.Object"}, MethodKind::Static);
        Method photo_row_lookup{};
        try {
            photo_row_lookup = this->methods.Resolve("", catalog_bindings::photo_emotion_table,
                                                     catalog_bindings::photo_emotion_row,
                                                     "RPG.GameCore.PhotoGraphConfigRow", {"RPG.GameCore.EmotionID"},
                                                     MethodKind::Static);
        } catch (const std::exception& error) {
            output.issues.push_back({-1, "PhotoGraphConfigRow lookup", error.what()});
        }
        CatalogDisplay display(*this);
        std::set<std::string> seen;
        auto rows = this->Rows<OfficialExpressionClip>(
            clip_config, clip_config_fields, "Entries",
            [&](void* row, const auto& row_fields, int index) {
                Scope entry_scope(*this);
                OfficialExpressionClip clip;
                const auto emotion_id =
                    Read<std::int32_t>(row, Field(row_fields, "EmotionID", "RPG.GameCore.EmotionID"));
                clip.clip_path = this->String(row, row_fields, "EmotionClipPath");
                auto* boxed_id = entry_scope.Keep(this->Call(enum_to_object, emotion_enum_type, emotion_id));
                auto name_res = this->Call(enum_name, emotion_enum_type, boxed_id);
                Require(name_res.call.returned, "EmotionID enum name lookup failed");
                if (name_res.object) {
                    entry_scope.Keep(name_res);
                    clip.id = this->Text(name_res.object);
                } else {
                    clip.id = std::to_string(emotion_id);
                }
                clip.display_name = clip.id;
                if (clip.id == "Default" || clip.clip_path.empty())
                    return OfficialExpressionClip{};
                if (photo_row_lookup.code) {
                    try {
                        auto photo_row = this->Call(photo_row_lookup, emotion_id);
                        if (photo_row.call.returned && photo_row.object) {
                            auto* kept_row = entry_scope.Keep(photo_row);
                            const auto localized = display.Localize(kept_row, "EmotionName");
                            if (!localized.empty())
                                clip.display_name = localized;
                        }
                    } catch (const std::exception& error) {
                        output.issues.push_back({index, "PhotoGraphConfigRow EmotionName", error.what()});
                    }
                }
                return clip;
            });
        for (const auto& issue : rows.issues)
            output.issues.push_back(issue);
        for (auto& clip : rows.rows) {
            if (!clip.id.empty() && !clip.clip_path.empty() && seen.insert(clip.id).second)
                output.clip_poses.push_back(std::move(clip));
        }
    } catch (const std::exception& error) {
        if (!output.talk_emotion_asset.available && output.talk_emotion_asset.error.empty())
            output.talk_emotion_asset.error = error.what();
        if (!output.emotion_clip_config_asset.available && output.emotion_clip_config_asset.error.empty())
            output.emotion_clip_config_asset.error = error.what();
        output.issues.push_back({-1, "AdventureExpressionSources", error.what()});
    }
    return output;
}
PresentationConfigInput CatalogSchema::ReadPresentationConfig(const std::string& path) {
    PresentationConfigInput output;
    output.path = path;
    Scope scope(*this);
    try {
        auto config = this->Config("CharacterConfig", path, scope);
        auto fields = this->metadata.ReadObjectFields(config);
        output = this->Presentation(config, fields, path);
    } catch (const std::exception& error) {
        output.initial_state.error = output.event_files.error = output.disabled_event_layers.error = error.what();
    }
    return output;
}
}
