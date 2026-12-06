#pragma once
#include <memory>
#include <hksr/managed/References.hpp>
#include <cstddef>
#include <string>
#include <vector>

namespace hksr::api {
struct CharacterModelComponent;
struct DeclaredField;
struct ArtAdmissionMethods {
    Method supply, unload, hide_weapons;
    std::size_t logical_path_offset = 0;
    bool has_logical_path = false;
    std::vector<std::string> binding_errors;
};
// Official model's logical Art slot is distinct from a prefab's resource path.
// Supplied GameObject must be an independently owned visual, never a live
// player or pooled model root. A returned call is NOT ownership/adoption proof;
// observe the model's Art and subsequent official lifecycle separately.
class ArtAdmission {
  public:
    HKSR_API explicit ArtAdmission(ArtAdmissionMethods methods);
    HKSR_API ~ArtAdmission();
    HKSR_API ArtAdmission(const ArtAdmission&) noexcept;
    HKSR_API ArtAdmission& operator=(const ArtAdmission&) noexcept;
    HKSR_API ObjectResult LogicalPath(CharacterModelComponent* model) const;
    HKSR_API CallResult Supply(CharacterModelComponent* model, void* managed_key, void* managed_logical_path,
                               bool option, void* callback, void* prepared_art) const;
    HKSR_API CallResult Unload(CharacterModelComponent* model, bool release_option) const;
    HKSR_API CallResult HideWeapons(CharacterModelComponent* model, void* managed_points) const;

  private:
    std::shared_ptr<const ArtAdmissionMethods> methods_;
};
HKSR_API ArtAdmissionMethods ResolveArtAdmissionMethods(MethodResolver& source,
                                                        const std::vector<DeclaredField>& model_fields);
}
