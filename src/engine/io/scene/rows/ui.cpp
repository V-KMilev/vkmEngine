#include "io/scene/rows/component_rows.h"

#include "ecs/component/ui/ui_button.h"
#include "ecs/component/ui/ui_canvas.h"
#include "ecs/component/ui/ui_choice.h"
#include "ecs/component/ui/ui_element.h"
#include "ecs/component/ui/ui_hint.h"
#include "ecs/component/ui/ui_image.h"
#include "ecs/component/ui/ui_key_binding.h"
#include "ecs/component/ui/ui_scroll.h"
#include "ecs/component/ui/ui_setting.h"
#include "ecs/component/ui/ui_slider.h"
#include "ecs/component/ui/ui_stack.h"
#include "ecs/component/ui/ui_stats.h"
#include "ecs/component/ui/ui_tab.h"
#include "ecs/component/ui/ui_text.h"
#include "ecs/component/ui/ui_text_field.h"
#include "ecs/component/ui/ui_toggle.h"

namespace Vkm::Engine::ComponentSerializer {

VKM_COMPONENT_ROW(UICanvas)
VKM_COMPONENT_ROW(UIElement)
VKM_COMPONENT_ROW(UIImage)
VKM_COMPONENT_ROW(UIText)
VKM_COMPONENT_ROW(UIButton)
VKM_COMPONENT_ROW(UIScroll)
VKM_COMPONENT_ROW(UIStack)
VKM_COMPONENT_ROW(UISlider)
VKM_COMPONENT_ROW(UIToggle)
VKM_COMPONENT_ROW(UIChoice)
VKM_COMPONENT_ROW(UISetting)
VKM_COMPONENT_ROW(UIKeyBinding)
VKM_COMPONENT_ROW(UITextField)
VKM_COMPONENT_ROW(UIStats)
VKM_COMPONENT_ROW(UIHint)
VKM_COMPONENT_ROW(UITab)

} // namespace Vkm::Engine::ComponentSerializer
