#include <hksr/model/ArtAdmission.hpp>
#include <hksr/native/Invocation.hpp>
#include <hksr/native/MetadataReader.hpp>
namespace hksr::api {
ArtAdmission::ArtAdmission(ArtAdmissionMethods methods)
    : methods_(std::make_shared<const ArtAdmissionMethods>(std::move(methods))) {}
ArtAdmission::~ArtAdmission() = default;
ArtAdmission::ArtAdmission(const ArtAdmission&) noexcept = default;
ArtAdmission& ArtAdmission::operator=(const ArtAdmission&) noexcept = default;

ObjectResult ArtAdmission::LogicalPath(CharacterModelComponent* model) const {
    ObjectResult out;
    if (model && methods_->has_logical_path)
        out.call.returned = native::CopyMemoryChecked(
            &out.object, reinterpret_cast<const unsigned char*>(model) + methods_->logical_path_offset, sizeof(void*));
    return out;
}
CallResult ArtAdmission::Supply(CharacterModelComponent* model, void* key, void* path, bool option, void* callback,
                                void* art) const {
    return native::CallVoid(methods_->supply, model, key, path, option, callback, art);
}
CallResult ArtAdmission::Unload(CharacterModelComponent* model, bool option) const {
    return native::CallVoid(methods_->unload, model, option);
}
CallResult ArtAdmission::HideWeapons(CharacterModelComponent* model, void* points) const {
    return native::CallVoid(methods_->hide_weapons, model, points);
}
}
