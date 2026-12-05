#include "esp_check.h"
#include "esp_timer.h"
#include "nvs_flash.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_zigbee.h"
#include "ezbee/zha.h"
#include "ota.h"

extern void catmate_zigbee_ready(void);
extern void catmate_zigbee_initialized(bool success, bool factory_new);
extern void catmate_zigbee_steering(bool success);
extern bool catmate_turn(void);
extern bool catmate_buzzer(bool on);

enum { turn_endpoint = 1, buzzer_endpoint = 2 };
static const char *TAG = "catmate_zigbee";
static const uint8_t model[] = "\x0b" "CatMateC500";
static const uint8_t manufacturer[] = "\x0b" "CatMate DIY";
static esp_timer_handle_t retry_timer;
static ezb_bdb_comm_mode_mask_t retry_mode;

static void retry_commissioning(void *arg)
{
    esp_zigbee_lock_acquire(portMAX_DELAY);
    ESP_ERROR_CHECK(ezb_bdb_start_top_level_commissioning(retry_mode));
    esp_zigbee_lock_release();
}

void catmate_zigbee_commission(ezb_bdb_comm_mode_mask_t mode, uint32_t delay_ms)
{
    if (delay_ms == 0) {
        ESP_ERROR_CHECK(ezb_bdb_start_top_level_commissioning(mode));
        return;
    }
    retry_mode = mode;
    ESP_ERROR_CHECK(esp_timer_start_once(retry_timer, (uint64_t)delay_ms * 1000));
}

static bool signal_handler(const ezb_app_signal_t *signal)
{
    switch (ezb_app_signal_get_type(signal)) {
    case EZB_ZDO_SIGNAL_SKIP_STARTUP:
        catmate_zigbee_ready();
        break;
    case EZB_BDB_SIGNAL_DEVICE_FIRST_START:
    case EZB_BDB_SIGNAL_DEVICE_REBOOT: {
        const ezb_bdb_comm_status_t *status = ezb_app_signal_get_params(signal);
        if (*status != EZB_BDB_STATUS_SUCCESS) {
            ESP_LOGW(TAG, "Zigbee initialization status: 0x%02x", *status);
        }
        catmate_zigbee_initialized(*status == EZB_BDB_STATUS_SUCCESS, ezb_bdb_is_factory_new());
        if (*status == EZB_BDB_STATUS_SUCCESS && !ezb_bdb_is_factory_new()) catmate_ota_confirm_boot();
        break;
    }
    case EZB_BDB_SIGNAL_STEERING: {
        const ezb_bdb_comm_status_t *status = ezb_app_signal_get_params(signal);
        if (*status == EZB_BDB_STATUS_SUCCESS) {
            ESP_LOGI(TAG, "Joined network on channel %u", ezb_nwk_get_current_channel());
            catmate_ota_confirm_boot();
        } else {
            ESP_LOGW(TAG, "Network steering status: 0x%02x", *status);
        }
        catmate_zigbee_steering(*status == EZB_BDB_STATUS_SUCCESS);
        break;
    }
    default:
        return false;
    }
    return true;
}

static bool command_handler(const ezb_zcl_raw_frame_t *frame)
{
    const ezb_zcl_cmd_hdr_t *header = frame->header;
    if (header->dst_ep != turn_endpoint || header->profile_id != EZB_AF_HA_PROFILE_ID ||
        header->cluster_id != EZB_ZCL_CLUSTER_ID_ON_OFF ||
        EZB_ZCL_CMD_FC_GET_FRAME_TYPE(header->fc) != EZB_ZCL_FRAME_TYPE_CLUSTER_SPECIFIC ||
        EZB_ZCL_CMD_FC_IS_MANUF_SPEC(header->fc) || EZB_ZCL_CMD_FC_IS_TO_CLI_DIRECTION(header->fc) ||
        header->cmd_id != EZB_ZCL_CMD_ON_OFF_ON_ID || frame->payload_length != 0) {
        return false;
    }

    if (header->dst_addr.addr_mode == EZB_ADDR_MODE_GROUP ||
        (header->dst_addr.addr_mode == EZB_ADDR_MODE_SHORT && header->dst_addr.u.short_addr >= 0xfff8)) {
        return true;
    }

    // On represents a button press, not a persistent switch state.
    bool accepted = !catmate_ota_busy() && catmate_turn();
    if (!EZB_ZCL_CMD_FC_IS_DIS_DEFAULT_RSP(header->fc)) {
        const ezb_zcl_default_rsp_cmd_t response = {
            .cmd_ctrl = {
                .dst_addr = header->src_addr,
                .dst_ep = header->src_ep,
                .src_ep = turn_endpoint,
                .cluster_id = header->cluster_id,
                .fc = { .direction = 1, .dis_default_rsp = 1 },
            },
            .payload = {
                .tsn = header->tsn,
                .rsp_to_cmd = header->cmd_id,
                .status_code = accepted ? EZB_ZCL_STATUS_SUCCESS : EZB_ZCL_STATUS_FAIL,
            },
        };
        ESP_ERROR_CHECK_WITHOUT_ABORT(ezb_zcl_default_rsp_cmd_req(&response));
    }
    return true;
}

static void core_action(ezb_zcl_core_action_callback_id_t id, void *data)
{
    if (id == EZB_ZCL_CORE_SET_ATTR_VALUE_CB_ID) {
        ezb_zcl_set_attr_value_message_t *message = data;
        if (message->info.dst_ep != buzzer_endpoint ||
            message->info.cluster_id != EZB_ZCL_CLUSTER_ID_ON_OFF ||
            message->info.cluster_role != EZB_ZCL_CLUSTER_SERVER ||
            message->in.attribute.id != EZB_ZCL_ATTR_ON_OFF_ON_OFF_ID) return;
        if (message->info.status != EZB_ZCL_STATUS_SUCCESS || !message->in.attribute.data.value ||
            message->in.attribute.data.size != 1) {
            message->out.result = EZB_ZCL_STATUS_FAIL;
            return;
        }
        uint8_t value = *(const uint8_t *)message->in.attribute.data.value;
        const bool allowed = value <= 1 && (value == 0 || !catmate_ota_busy());
        message->out.result = allowed && catmate_buzzer(value != 0) ? EZB_ZCL_STATUS_SUCCESS : EZB_ZCL_STATUS_FAIL;
        return;
    }
    catmate_ota_core_action(id, data);
}

static ezb_af_ep_desc_t create_on_off_endpoint(uint8_t id)
{
    const ezb_af_ep_config_t config = {
        .ep_id = id,
        .app_profile_id = EZB_AF_HA_PROFILE_ID,
        .app_device_id = EZB_ZHA_ON_OFF_OUTPUT_DEVICE_ID,
    };
    ezb_af_ep_desc_t ep = ezb_af_create_endpoint_desc(&config);
    ESP_ERROR_CHECK(ep ? ESP_OK : ESP_ERR_NO_MEM);

    ezb_zcl_cluster_desc_t basic = ezb_zcl_basic_create_cluster_desc(NULL, EZB_ZCL_CLUSTER_SERVER);
    ESP_ERROR_CHECK(basic ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(ezb_zcl_basic_cluster_desc_add_attr(basic, EZB_ZCL_ATTR_BASIC_MANUFACTURER_NAME_ID, manufacturer));
    ESP_ERROR_CHECK(ezb_zcl_basic_cluster_desc_add_attr(basic, EZB_ZCL_ATTR_BASIC_MODEL_IDENTIFIER_ID, model));
    ESP_ERROR_CHECK(ezb_af_endpoint_add_cluster_desc(ep, basic));

    ezb_zcl_cluster_desc_t identify = ezb_zcl_identify_create_cluster_desc(NULL, EZB_ZCL_CLUSTER_SERVER);
    ESP_ERROR_CHECK(identify ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(ezb_af_endpoint_add_cluster_desc(ep, identify));

    const ezb_zcl_on_off_cluster_server_config_t on_off_config = { .on_off = false };
    ezb_zcl_cluster_desc_t on_off = ezb_zcl_on_off_create_cluster_desc(&on_off_config, EZB_ZCL_CLUSTER_SERVER);
    ESP_ERROR_CHECK(on_off ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(ezb_af_endpoint_add_cluster_desc(ep, on_off));
    return ep;
}

static void register_device(void)
{
    ezb_af_device_desc_t device = ezb_af_create_device_desc();
    ESP_ERROR_CHECK(device ? ESP_OK : ESP_ERR_NO_MEM);
    ezb_af_ep_desc_t turn = create_on_off_endpoint(turn_endpoint);
    catmate_ota_add_cluster(turn);
    ESP_ERROR_CHECK(ezb_af_device_add_endpoint_desc(device, turn));
    ESP_ERROR_CHECK(ezb_af_device_add_endpoint_desc(device, create_on_off_endpoint(buzzer_endpoint)));
    ESP_ERROR_CHECK(ezb_af_device_desc_register(device));
    ezb_zcl_raw_command_handler_register(command_handler);
    ezb_zcl_core_action_handler_register(core_action);
}

static void zigbee_task(void *arg)
{
    const esp_zigbee_config_t config = {
        .device_config = {
            .device_type = EZB_NWK_DEVICE_TYPE_END_DEVICE,
            .zed_config = { .ed_timeout = EZB_NWK_ED_TIMEOUT_64MIN, .keep_alive = 4000 },
        },
        .platform_config = {
            .storage_partition_name = "nvs",
            .radio_config = { .radio_mode = ESP_ZIGBEE_RADIO_MODE_NATIVE },
        },
    };
    const esp_timer_create_args_t timer_config = { .callback = retry_commissioning, .name = "zigbee_retry" };
    ESP_ERROR_CHECK(esp_timer_create(&timer_config, &retry_timer));
    ESP_ERROR_CHECK(esp_zigbee_init(&config));
    ezb_nwk_set_rx_on_when_idle(true);
    ezb_aps_secur_enable_distributed_security(false);
    ESP_ERROR_CHECK(ezb_bdb_set_primary_channel_set(1U << 11));
    ESP_ERROR_CHECK(ezb_bdb_set_secondary_channel_set(0x07fff800));
    ESP_ERROR_CHECK(ezb_app_signal_add_handler(signal_handler));
    register_device();
    ESP_ERROR_CHECK(esp_zigbee_start(false));
    ESP_ERROR_CHECK(esp_zigbee_launch_mainloop());
    ESP_ERROR_CHECK(esp_zigbee_deinit());
    vTaskDelete(NULL);
}

void catmate_zigbee_start(void)
{
    ESP_ERROR_CHECK(nvs_flash_init());
    ESP_LOGI(TAG, "Starting Zigbee end device");
    ESP_ERROR_CHECK(xTaskCreate(zigbee_task, "zigbee", 6144, NULL, 5, NULL) == pdPASS ? ESP_OK : ESP_ERR_NO_MEM);
}
