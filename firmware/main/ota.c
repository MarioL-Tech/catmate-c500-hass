#include <stdio.h>
#include <string.h>

#include "esp_check.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_zigbee.h"
#include "ezbee/zcl/cluster/ota_upgrade.h"
#include "hardware.h"
#include "ota.h"

extern const uint16_t catmate_ota_manufacturer;
extern const uint16_t catmate_ota_image_type;
extern bool catmate_ota_parse_begin(uint32_t version, uint32_t total, uint32_t capacity);
extern int32_t catmate_ota_parse_block(uint32_t offset, const uint8_t *bytes, uint8_t length);
extern bool catmate_ota_parse_complete(void);

static const char *TAG = "catmate_ota";
static uint32_t current_version = CATMATE_OTA_VERSION;
static const esp_partition_t *partition;
static esp_ota_handle_t handle;
static uint32_t incoming_version;
static enum { IDLE, RECEIVING, CHECKED, APPLYING } phase;

bool catmate_ota_busy(void)
{
    return phase != IDLE;
}

static bool matches(uint16_t manufacturer, uint16_t type, uint32_t version)
{
    return manufacturer == catmate_ota_manufacturer && type == catmate_ota_image_type &&
           version > current_version && version != UINT32_MAX;
}

static void abort_download(void)
{
    if (phase == RECEIVING) ESP_ERROR_CHECK_WITHOUT_ABORT(esp_ota_abort(handle));
    phase = IDLE;
    partition = NULL;
    handle = 0;
}

static esp_err_t progress(const ezb_zcl_ota_upgrade_client_progress_message_t *message)
{
    switch (message->in.progress) {
    case EZB_ZCL_OTA_UPGRADE_PROGRESS_START: {
        abort_download();
        if (!catmate_hw_idle()) return ESP_ERR_INVALID_STATE;
        const ezb_zcl_ota_upgrade_client_progress_start_t *start = &message->in.start;
        if (!matches(start->manuf_code, start->image_type, start->file_version)) return ESP_ERR_INVALID_ARG;
        partition = esp_ota_get_next_update_partition(NULL);
        if (!partition || partition == esp_ota_get_running_partition()) return ESP_ERR_NOT_FOUND;
        if (!catmate_ota_parse_begin(start->file_version, start->image_size, partition->size)) return ESP_ERR_INVALID_SIZE;
        ESP_RETURN_ON_ERROR(esp_ota_begin(partition, OTA_SIZE_UNKNOWN, &handle), TAG, "Begin update");
        incoming_version = start->file_version;
        phase = RECEIVING;
        ESP_LOGI(TAG, "Downloading version %lu to %s (%lu bytes)", incoming_version, partition->label, start->image_size);
        return ESP_OK;
    }
    case EZB_ZCL_OTA_UPGRADE_PROGRESS_RECEIVING: {
        if (phase != RECEIVING) return ESP_ERR_INVALID_STATE;
        const ezb_zcl_ota_upgrade_client_progress_receiving_t *block = &message->in.receiving;
        if (!block->block) return ESP_ERR_INVALID_ARG;
        int32_t count = catmate_ota_parse_block(block->file_offset, block->block, block->block_size);
        if (count < 0) return ESP_ERR_INVALID_RESPONSE;
        if (!count) return ESP_OK;
        return esp_ota_write(handle, block->block + block->block_size - count, count);
    }
    case EZB_ZCL_OTA_UPGRADE_PROGRESS_CHECK: {
        const ezb_zcl_ota_upgrade_client_progress_check_t *check = &message->in.check;
        if (phase != RECEIVING || !catmate_ota_parse_complete() ||
            !matches(check->manuf_code, check->image_type, check->file_version) ||
            check->file_version != incoming_version) return ESP_ERR_INVALID_RESPONSE;
        esp_err_t result = esp_ota_end(handle);
        // esp_ota_end consumes the handle, including on error.
        phase = IDLE;
        handle = 0;
        ESP_RETURN_ON_ERROR(result, TAG, "Validate application image");
        esp_app_desc_t desc;
        ESP_RETURN_ON_ERROR(esp_ota_get_partition_description(partition, &desc), TAG, "Read application description");
        char version[32];
        snprintf(version, sizeof(version), "catmate-%lu", incoming_version);
        if (strncmp(desc.project_name, "catmate", sizeof(desc.project_name)) != 0 ||
            strncmp(desc.version, version, sizeof(desc.version)) != 0) return ESP_ERR_INVALID_VERSION;
        phase = CHECKED;
        return ESP_OK;
    }
    case EZB_ZCL_OTA_UPGRADE_PROGRESS_APPLY: {
        const ezb_zcl_ota_upgrade_client_progress_apply_t *apply = &message->in.apply;
        if (phase != CHECKED || !matches(apply->manuf_code, apply->image_type, apply->file_version) ||
            apply->file_version != incoming_version) return ESP_ERR_INVALID_RESPONSE;
        phase = APPLYING;
        return ESP_OK;
    }
    case EZB_ZCL_OTA_UPGRADE_PROGRESS_FINISH:
        if (phase != APPLYING) return ESP_ERR_INVALID_STATE;
        ESP_RETURN_ON_ERROR(esp_ota_set_boot_partition(partition), TAG, "Select verified application");
        ESP_LOGI(TAG, "Booting version %lu", incoming_version);
        esp_restart();
        return ESP_OK;
    case EZB_ZCL_OTA_UPGRADE_PROGRESS_ABORT:
        abort_download();
        ESP_LOGW(TAG, "Update aborted; running application unchanged");
        return ESP_OK;
    default:
        return ESP_ERR_NOT_SUPPORTED;
    }
}

void catmate_ota_core_action(ezb_zcl_core_action_callback_id_t id, void *data)
{
    switch (id) {
    case EZB_ZCL_CORE_OTA_UPGRADE_QUERY_NEXT_IMAGE_RSP_CB_ID: {
        ezb_zcl_ota_upgrade_query_next_image_rsp_message_t *message = data;
        const ezb_zcl_ota_upgrade_new_image_t *image = &message->in.image;
        message->out.result = image->status != EZB_ZCL_OTA_UPGRADE_STATUS_CODE_SUCCESS ||
            matches(image->manuf_code, image->image_type, image->file_version)
            ? EZB_ZCL_STATUS_SUCCESS : EZB_ZCL_STATUS_ABORT;
        break;
    }
    case EZB_ZCL_CORE_OTA_UPGRADE_CLIENT_PROGRESS_CB_ID: {
        ezb_zcl_ota_upgrade_client_progress_message_t *message = data;
        esp_err_t result = progress(message);
        if (result != ESP_OK) {
            ESP_LOGW(TAG, "OTA progress %d failed: %s", message->in.progress, esp_err_to_name(result));
            abort_download();
        }
        message->out.result = result == ESP_OK ? EZB_ZCL_STATUS_SUCCESS : EZB_ZCL_STATUS_ABORT;
        break;
    }
    default:
        break;
    }
}

void catmate_ota_add_cluster(ezb_af_ep_desc_t ep)
{
    const ezb_zcl_ota_upgrade_cluster_client_config_t config = {
        .upgrade_server_id = EZB_ZCL_OTA_UPGRADE_UPGRADE_SERVER_ID_DEFAULT_VALUE,
        .image_upgrade_status = EZB_ZCL_OTA_UPGRADE_IMAGE_UPGRADE_STATUS_DEFAULT_VALUE,
        .manufacturer_id = catmate_ota_manufacturer,
        .image_type_id = catmate_ota_image_type,
    };
    ezb_zcl_cluster_desc_t cluster = ezb_zcl_ota_upgrade_create_cluster_desc(&config, EZB_ZCL_CLUSTER_CLIENT);
    ESP_ERROR_CHECK(cluster ? ESP_OK : ESP_ERR_NO_MEM);
    ESP_ERROR_CHECK(ezb_zcl_ota_upgrade_cluster_desc_add_attr(cluster, EZB_ZCL_ATTR_OTA_UPGRADE_CURRENT_FILE_VERSION_ID, &current_version));
    ESP_ERROR_CHECK(ezb_af_endpoint_add_cluster_desc(ep, cluster));
    ESP_LOGI(TAG, "Firmware version %lu", current_version);
}

void catmate_ota_confirm_boot(void)
{
    esp_ota_img_states_t state;
    if (esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK && state == ESP_OTA_IMG_PENDING_VERIFY) {
        ESP_ERROR_CHECK(esp_ota_mark_app_valid_cancel_rollback());
        ESP_LOGI(TAG, "Firmware version %lu confirmed", current_version);
    }
}
