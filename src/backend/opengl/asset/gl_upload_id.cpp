#include "asset/gl_upload_id.h"

namespace Vkm::Engine {

namespace {

uint64_t g_lastUpload = 0;  ///< The last number handed out.

} // namespace

uint64_t newUploadId() {
    return ++g_lastUpload;
}

} // namespace Vkm::Engine
