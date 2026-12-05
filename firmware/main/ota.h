#pragma once

#include "ezbee/af.h"
#include "ezbee/zcl/zcl_core.h"

void catmate_ota_add_cluster(ezb_af_ep_desc_t ep);
void catmate_ota_confirm_boot(void);
bool catmate_ota_busy(void);
void catmate_ota_core_action(ezb_zcl_core_action_callback_id_t id, void *data);
