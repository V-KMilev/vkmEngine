#include "panels/inspector/cards.h"
#include "panels/inspector/component_cards.h"

#include "ecs/component/net/net_local.h"

namespace Vkm::Engine {

CardInfo cardInfo(Tag<NetLocal>) {
    const char* hint = "Keeps it and everything below off the wire: each end runs its own, as scenery";
    return {"Net Local", AddSection::Net, hint, EditorIcon::NetLocal};
}

VKM_COMPONENT_CARD(NetLocal)

} // namespace Vkm::Engine
