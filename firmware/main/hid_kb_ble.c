/*
 * ============================================================================
 * BLE HID 键盘的传输层
 * ----------------------------------------------------------------------------
 * 组成：ESP32-S3 内置 BLE 控制器 + NimBLE host + IDF 自带 esp_hid 的 device 侧
 *      （esp_hidd_dev_init / esp_hidd_dev_input_set）。GATT 由 esp_hid 与 NimBLE
 *      的 HID 服务（CONFIG_BT_NIMBLE_HID_SERVICE）自己建，本文件不手写任何 GATT。
 *
 * 为什么不选 Bluedroid：NimBLE 只做 BLE，RAM/flash 占用明显更小；v5.4.4 的
 * esp_hid 用 src/nimble_hidd.c 支持 NimBLE device 侧，没有硬性限制。
 *
 * 线程模型（没有一处在自己写 ISR）：
 *   - 初始化在调用者任务（app_main）里同步跑完，只启动不等待；
 *   - 广播/连接/配对事件在 NimBLE host 任务或 esp_event 任务里被回调；
 *   - 发报告由调用者任务（1 秒 tick 或按键处理）直接调 esp_hidd_dev_input_set，
 *     NimBLE 内部负责排队，不会阻塞调用者太久。
 * ============================================================================
 */
#include "hid_kb_internal.h"

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_bt.h"
#include "esp_event.h"
#include "esp_log.h"

#include "host/ble_gap.h"
#include "host/ble_hs.h"
#include "host/ble_hs_adv.h"
#include "host/ble_sm.h"
#include "host/ble_store.h"
#include "nimble/nimble_port.h"
#include "nimble/nimble_port_freertos.h"
#include "services/gap/ble_svc_gap.h"

#include "esp_hidd.h"

#include "app_config.h"

/* NimBLE 的 store/config 头文件只声明了 read/write/delete，没有声明 init；
 * IDF 的 esp_hid_device 例程也是自己前置声明的，这里照做（不是遗漏）。 */
void ble_store_config_init(void);

static const char *TAG = "hid_kb_ble";

/* 配对方式沿用 IDF esp_hid_device 例程的默认：设备"能显示"6 位码、主机侧输入。
 * 口令来自 Kconfig 的 CONFIG_APP_BLE_PASSKEY（menuconfig 可改，范围 100000..999999）。
 * 它是配对口令、不是密钥，所以放 Kconfig 只是为了"能改"，不涉及保密要求。 */
#define HID_KB_PAIRING_PASSKEY      ((uint32_t)APP_CFG_BLE_PASSKEY)

/* 广播里带的 16 位服务 UUID：HID over GATT（0x1812），主机靠它认出这是键盘 */
#define HID_KB_ADV_UUID16_HID       0x1812

/* 广播包里留给设备名的字节数：31(上限) - flags(3) - uuids16(4) - 类型/长度(2) */
#define HID_KB_ADV_NAME_MAX         22
_Static_assert(sizeof(HID_KB_DEVICE_NAME) - 1 <= HID_KB_ADV_NAME_MAX,
               "广播名太长：31 字节的 legacy 广播包放不下，请缩短 HID_KB_DEVICE_NAME");

/* ------------------------------------------------------------------------- */
/* 报告描述符：标准 boot 键盘（8 字节输入：modifier + reserved + 6 keycode）  */
/* ------------------------------------------------------------------------- */
static const uint8_t s_report_map[] = {
    0x05, 0x01,        /* Usage Page (Generic Desktop) */
    0x09, 0x06,        /* Usage (Keyboard) */
    0xA1, 0x01,        /* Collection (Application) */
    0x85, 0x01,        /*   Report ID (1) —— 与 HID_KB_REPORT_ID_INPUT 一致 */
    0x05, 0x07,        /*   Usage Page (Keyboard/Keypad) */
    0x19, 0xE0,        /*   Usage Minimum (0xE0 = Left Ctrl) */
    0x29, 0xE7,        /*   Usage Maximum (0xE7 = Right GUI) */
    0x15, 0x00,        /*   Logical Minimum (0) */
    0x25, 0x01,        /*   Logical Maximum (1) */
    0x75, 0x01,        /*   Report Size (1 bit) */
    0x95, 0x08,        /*   Report Count (8) → 第 0 字节：8 个修饰键位 */
    0x81, 0x02,        /*   Input (Data,Var,Abs) */
    0x95, 0x01,        /*   Report Count (1) */
    0x75, 0x08,        /*   Report Size (8 bits) */
    0x81, 0x03,        /*   Input (Const) → 第 1 字节：保留位，固定 0 */
    0x95, 0x06,        /*   Report Count (6) */
    0x75, 0x08,        /*   Report Size (8 bits) */
    0x15, 0x00,        /*   Logical Minimum (0) */
    0x25, 0x65,        /*   Logical Maximum (101) */
    0x05, 0x07,        /*   Usage Page (Keyboard/Keypad) */
    0x19, 0x00,        /*   Usage Minimum (0) */
    0x29, 0x65,        /*   Usage Maximum (101) */
    0x81, 0x00,        /*   Input (Data,Array) → 第 2..7 字节：6 个 keycode */
    0x05, 0x08,        /*   Usage Page (LEDs) */
    0x19, 0x01,        /*   Usage Minimum (Num Lock) */
    0x29, 0x05,        /*   Usage Maximum (Kana) */
    0x95, 0x05,        /*   Report Count (5) */
    0x75, 0x01,        /*   Report Size (1 bit) */
    0x91, 0x02,        /*   Output (Data,Var,Abs) → 主机点亮 Caps/Num Lock 用 */
    0x95, 0x01,        /*   Report Count (1) */
    0x75, 0x03,        /*   Report Size (3 bits) */
    0x91, 0x03,        /*   Output (Const) */
    0xC0,              /* End Collection */
};

static esp_hid_raw_report_map_t s_report_maps[] = {
    {
        .data = s_report_map,
        .len = (uint16_t)sizeof(s_report_map),
    },
};

/* VID/PID 只是让主机认出"这是键盘"，不参与配对；0x303A 是乐鑫的 USB VID。
 * 序列号留给主机侧区分多台设备用，取固定串即可（不涉及任何密钥）。 */
static esp_hid_device_config_t s_hid_config = {
    .vendor_id = 0x303A,
    .product_id = 0x0001,
    .version = 0x0100,
    .device_name = HID_KB_DEVICE_NAME,
    .manufacturer_name = "Espressif",
    .serial_number = "WC-KB-01",
    .report_maps = s_report_maps,
    .report_maps_len = 1,
};

/* ------------------------------------------------------------------------- */
/* 状态                                                                       */
/* ------------------------------------------------------------------------- */
static esp_hidd_dev_t *s_hid_dev;
static bool s_started;
static bool s_host_connected;

static struct ble_hs_adv_fields s_adv_fields;      /* 主广播：flags + HID UUID + 名字 */
static struct ble_hs_adv_fields s_scan_rsp_fields; /* 扫描响应：appearance + 发射功率 */
static ble_uuid16_t s_adv_uuid_hid = BLE_UUID16_INIT(HID_KB_ADV_UUID16_HID);

/* ------------------------------------------------------------------------- */
/* 广播                                                                       */
/* ------------------------------------------------------------------------- */
static int hid_kb_ble_gap_event(struct ble_gap_event *event, void *arg);

static int hid_kb_ble_adv_start(void)
{
    if (s_hid_dev == NULL) {
        return BLE_HS_EDISABLED;
    }
    if (s_host_connected) {
        return 0; /* 已连上主机：不重复广播 */
    }
    if (ble_gap_adv_active()) {
        return 0; /* 已在广播：不重复开 */
    }

    /*
     * 字节预算（legacy 广播 31 字节上限）：
     *   flags(3) + 16 位服务 UUID(4) + 名字(2 + 21) = 30 ✓
     * appearance 与发射功率放扫描响应（4 + 3 = 7 字节）✓
     * 名字用 complete 形式：蓝牙列表里能直接看到全名。
     */
    memset(&s_adv_fields, 0, sizeof(s_adv_fields));
    s_adv_fields.flags = BLE_HS_ADV_F_DISC_GEN | BLE_HS_ADV_F_BREDR_UNSUP;
    s_adv_fields.uuids16 = &s_adv_uuid_hid;
    s_adv_fields.num_uuids16 = 1;
    s_adv_fields.uuids16_is_complete = 1;
    s_adv_fields.name = (uint8_t *)HID_KB_DEVICE_NAME;
    s_adv_fields.name_len = (uint8_t)(sizeof(HID_KB_DEVICE_NAME) - 1);
    s_adv_fields.name_is_complete = 1;

    int rc = ble_gap_adv_set_fields(&s_adv_fields);
    if (rc != 0) {
        ESP_LOGE(TAG, "设置广播数据失败 rc=%d", rc);
        return rc;
    }

    memset(&s_scan_rsp_fields, 0, sizeof(s_scan_rsp_fields));
    s_scan_rsp_fields.appearance = ESP_HID_APPEARANCE_KEYBOARD;
    s_scan_rsp_fields.appearance_is_present = 1;
    s_scan_rsp_fields.tx_pwr_lvl_is_present = 1;
    s_scan_rsp_fields.tx_pwr_lvl = BLE_HS_ADV_TX_PWR_LVL_AUTO;

    rc = ble_gap_adv_rsp_set_fields(&s_scan_rsp_fields);
    if (rc != 0) {
        /* 扫描响应失败不致命：主广播里的 HID UUID 与名字已经够主机识别 */
        ESP_LOGW(TAG, "设置扫描响应失败 rc=%d（appearance 可能缺失，不影响输入）", rc);
    }

    struct ble_gap_adv_params adv_params;
    memset(&adv_params, 0, sizeof(adv_params));
    adv_params.conn_mode = BLE_GAP_CONN_MODE_UND;
    adv_params.disc_mode = BLE_GAP_DISC_MODE_GEN;
    /* 30~50ms 是键盘类设备常用的广播间隔：配对快、功耗可接受 */
    adv_params.itvl_min = BLE_GAP_ADV_ITVL_MS(30);
    adv_params.itvl_max = BLE_GAP_ADV_ITVL_MS(50);

    /* 一直广播（BLE_HS_FOREVER）：没有连接就当普通时钟用，不反复开关射频 */
    rc = ble_gap_adv_start(BLE_OWN_ADDR_PUBLIC, NULL, BLE_HS_FOREVER, &adv_params,
                           hid_kb_ble_gap_event, NULL);
    if (rc != 0) {
        ESP_LOGE(TAG, "启动广播失败 rc=%d", rc);
        return rc;
    }
    ESP_LOGI(TAG, "开始广播：名称 \"%s\"，HID 服务 0x%04X（在主机蓝牙列表里选它配对）",
             HID_KB_DEVICE_NAME, HID_KB_ADV_UUID16_HID);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* GAP 事件：连接/断开/配对                                                   */
/* ------------------------------------------------------------------------- */
static int hid_kb_ble_gap_event(struct ble_gap_event *event, void *arg)
{
    (void)arg;
    struct ble_gap_conn_desc desc;

    switch (event->type) {
    case BLE_GAP_EVENT_CONNECT:
        if (event->connect.status == 0) {
            s_host_connected = true;
            ESP_LOGI(TAG, "主机已连接（连接句柄 %u）", (unsigned)event->connect.conn_handle);
        } else {
            /* 连接尝试失败：继续广播，别让设备卡在"半连接"状态 */
            ESP_LOGW(TAG, "连接建立失败 status=%d，重新广播", event->connect.status);
            hid_kb_ble_adv_start();
        }
        return 0;

    case BLE_GAP_EVENT_DISCONNECT:
        s_host_connected = false;
        ESP_LOGW(TAG, "主机断开 reason=0x%02x，重新广播", (unsigned)event->disconnect.reason);
        hid_kb_ble_adv_start();
        return 0;

    case BLE_GAP_EVENT_ADV_COMPLETE:
        /* 广播被停止/超时：只要没连上就再开一次 */
        hid_kb_ble_adv_start();
        return 0;

    case BLE_GAP_EVENT_ENC_CHANGE:
        ESP_LOGI(TAG, "链路加密状态变化 status=%d（0 表示已加密，可以发按键）",
                 event->enc_change.status);
        return 0;

    case BLE_GAP_EVENT_SUBSCRIBE:
        /* 主机会对输入报告的 CCCD 订阅；订阅之后 notify 才会真正到达主机 */
        ESP_LOGI(TAG, "主机订阅变化：attr=%u notify %d→%d",
                 (unsigned)event->subscribe.attr_handle,
                 (int)event->subscribe.prev_notify, (int)event->subscribe.cur_notify);
        return 0;

    case BLE_GAP_EVENT_PASSKEY_ACTION: {
        /*
         * 配对口令：沿用 esp_hid 例程的 DISP_ONLY 方式 —— 设备把 Kconfig 里的口令
         * 报给主机（下面的日志会打印出来），用户在主机上输入。
         * 不在这里做任何阻塞等待。
         */
        struct ble_sm_io pkey;
        memset(&pkey, 0, sizeof(pkey));
        pkey.action = event->passkey.params.action;

        if (event->passkey.params.action == BLE_SM_IOACT_DISP) {
            pkey.passkey = HID_KB_PAIRING_PASSKEY;
            ESP_LOGI(TAG, "请在主机上输入配对码 %06u", (unsigned)HID_KB_PAIRING_PASSKEY);
        } else if (event->passkey.params.action == BLE_SM_IOACT_NUMCMP) {
            pkey.numcmp_accept = 1;
            ESP_LOGI(TAG, "主机要求数字比对，自动确认");
        } else {
            /* OOB / 反向输入等：本设备没有对应能力，明确记一笔而不是硬注入 */
            ESP_LOGW(TAG, "主机要求的配对动作 %d 不受支持（该主机可能配对失败）",
                     event->passkey.params.action);
            return 0;
        }

        int rc = ble_sm_inject_io(event->passkey.conn_handle, &pkey);
        if (rc != 0) {
            ESP_LOGE(TAG, "注入配对输入失败 rc=%d", rc);
        }
        return 0;
    }

    case BLE_GAP_EVENT_REPEAT_PAIRING:
        /* 主机里的旧绑定失效：删掉旧记录后让主机重新配对（键盘场景这是最省事的做法） */
        if (ble_gap_conn_find(event->repeat_pairing.conn_handle, &desc) == 0) {
            ble_store_util_delete_peer(&desc.peer_id_addr);
        }
        ESP_LOGW(TAG, "重复配对：已删除旧绑定，重新配对");
        return BLE_GAP_REPEAT_PAIRING_RETRY;

    default:
        return 0;
    }
}

/* ------------------------------------------------------------------------- */
/* esp_hid device 事件                                                        */
/* ------------------------------------------------------------------------- */
static void hid_kb_ble_hidd_event(void *handler_args, esp_event_base_t base, int32_t id, void *event_data)
{
    (void)handler_args;
    (void)base;
    const esp_hidd_event_t event = (esp_hidd_event_t)id;
    const esp_hidd_event_data_t *param = (const esp_hidd_event_data_t *)event_data;

    switch (event) {
    case ESP_HIDD_START_EVENT:
        /* NimBLE 同步完成：GATT 服务已可用，这时才能广播 */
        ESP_LOGI(TAG, "BLE 协议栈就绪（NimBLE + esp_hid device）");
        hid_kb_ble_adv_start();
        break;

    case ESP_HIDD_CONNECT_EVENT:
        s_host_connected = true;
        ESP_LOGI(TAG, "HID 设备已连接，键盘可发送");
        break;

    case ESP_HIDD_DISCONNECT_EVENT:
        s_host_connected = false;
        ESP_LOGW(TAG, "HID 设备断开：%s",
                 esp_hid_disconnect_reason_str(esp_hidd_dev_transport_get(param->disconnect.dev),
                                               param->disconnect.reason));
        hid_kb_ble_adv_start();
        break;

    case ESP_HIDD_PROTOCOL_MODE_EVENT:
        /* 主机可切 boot/report 协议；我们的 8 字节报告两种模式同构，无需分支处理 */
        ESP_LOGI(TAG, "主机切换协议模式：%s",
                 param->protocol_mode.protocol_mode ? "REPORT" : "BOOT");
        break;

    case ESP_HIDD_CONTROL_EVENT:
        ESP_LOGI(TAG, "HID 控制点：%s", param->control.control ? "退出 suspend" : "suspend");
        break;

    case ESP_HIDD_OUTPUT_EVENT:
        /* 主机下发 LED 状态（Caps/Num Lock），本产品没有指示灯，只记录 */
        ESP_LOGD(TAG, "主机 LED 报告 len=%u（本设备无指示灯，忽略）", (unsigned)param->output.length);
        break;

    default:
        break;
    }
}

/* ------------------------------------------------------------------------- */
/* 启动 / 停止 / 发送                                                         */
/* ------------------------------------------------------------------------- */
static void hid_kb_ble_host_task(void *param)
{
    (void)param;
    ESP_LOGI(TAG, "NimBLE host 任务启动");
    nimble_port_run();          /* 只有 nimble_port_stop() 才会返回 */
    nimble_port_freertos_deinit();
}

esp_err_t hid_kb_ble_start(void)
{
    if (s_started) {
        return ESP_OK;
    }

    esp_err_t err;

    /* 1) BLE 控制器：只开 BLE（ESP32-S3 没有经典蓝牙） */
    esp_bt_controller_config_t bt_cfg = BT_CONTROLLER_INIT_CONFIG_DEFAULT();
    err = esp_bt_controller_init(&bt_cfg);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_bt_controller_init 失败：%s", esp_err_to_name(err));
        return err;
    }
    err = esp_bt_controller_enable(ESP_BT_MODE_BLE);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_bt_controller_enable 失败：%s", esp_err_to_name(err));
        (void)esp_bt_controller_deinit();
        return err;
    }

    /* 2) NimBLE host 栈（此时还没启动 host 任务） */
    err = esp_nimble_init();
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_nimble_init 失败：%s", esp_err_to_name(err));
        (void)esp_bt_controller_disable();
        (void)esp_bt_controller_deinit();
        return err;
    }

    /*
     * 3) 配对参数（与 esp_hid_device 例程一致）：
     *    - 设备只能显示 6 位码（DISP_ONLY），口令取 CONFIG_APP_BLE_PASSKEY；
     *    - bonding=1 保存绑定，mitm=1 要求认证配对，sc=1 用 LE Secure Connections。
     *    若某个手机只支持 Just Works，会把 mitm 降级，流程仍然可用。
     */
    ble_hs_cfg.sm_io_cap = BLE_SM_IO_CAP_DISP_ONLY;
    ble_hs_cfg.sm_bonding = 1;
    ble_hs_cfg.sm_mitm = 1;
    ble_hs_cfg.sm_sc = 1;
    ble_hs_cfg.sm_our_key_dist = BLE_SM_PAIR_KEY_DIST_ID | BLE_SM_PAIR_KEY_DIST_ENC;
    ble_hs_cfg.sm_their_key_dist = BLE_SM_PAIR_KEY_DIST_ID | BLE_SM_PAIR_KEY_DIST_ENC;

    /* 4) esp_hid device 侧：内部会注册 NimBLE 的 HID/GAP/GATT/BAS 服务并接上
     *    GATTS 回调，所以本文件一行 GATT 都不用写。 */
    err = esp_hidd_dev_init(&s_hid_config, ESP_HID_TRANSPORT_BLE, hid_kb_ble_hidd_event, &s_hid_dev);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "esp_hidd_dev_init 失败：%s", esp_err_to_name(err));
        s_hid_dev = NULL;
        (void)esp_bt_controller_disable();
        (void)esp_bt_controller_deinit();
        return err;
    }

    /* 5) 绑定记录落 NVS（CONFIG_BT_NIMBLE_NVS_PERSIST=y），重启后不用重新配对。
     *    store_status_cb 在"存储满/满了要淘汰谁"时被调用，用 NimBLE 现成的策略即可。 */
    ble_store_config_init();
    ble_hs_cfg.store_status_cb = ble_store_util_status_rr;

    /* 6) GAP 设备名（放在 esp_hidd_dev_init 之后：它会先初始化 GAP 服务） */
    int rc = ble_svc_gap_device_name_set(HID_KB_DEVICE_NAME);
    if (rc != 0) {
        ESP_LOGW(TAG, "设置 GAP 设备名失败 rc=%d（广播名仍然有效）", rc);
    }

    /* 7) 启动 NimBLE host 任务（该函数返回 void：任务起不来只会在里面断言，
     *    外部看不到错误码）。同步完成后会回调 ESP_HIDD_START_EVENT，那时开始广播。 */
    nimble_port_freertos_init(hid_kb_ble_host_task);

    s_started = true;
    ESP_LOGI(TAG, "BLE HID 键盘已启动：名称 \"%s\"，配对口令 %06u（来自 CONFIG_APP_BLE_PASSKEY）",
             HID_KB_DEVICE_NAME, (unsigned)HID_KB_PAIRING_PASSKEY);
    return ESP_OK;
}

esp_err_t hid_kb_ble_stop(void)
{
    if (!s_started) {
        return ESP_OK;
    }
    /*
     * 只停广播、注销 HID 设备；BT 控制器与 NimBLE host 任务保持运行。
     * 原因：本产品生命周期内不关蓝牙，而 nimble_port_stop() 需要 host 任务配合
     * 退出，在没有实物验证的情况下贸然拆栈（顺序错就会 panic）风险大于收益。
     * 因此本函数之后不支持再次 hid_kb_ble_start()（控制器已初始化过一次）。
     */
    (void)ble_gap_adv_stop();
    if (s_hid_dev != NULL) {
        (void)esp_hidd_dev_deinit(s_hid_dev);
        s_hid_dev = NULL;
    }
    s_host_connected = false;
    s_started = false;
    ESP_LOGI(TAG, "已停止广播并注销 HID 设备（蓝牙控制器保持运行）");
    return ESP_OK;
}

bool hid_kb_ble_connected(void)
{
    return s_started && s_host_connected;
}

esp_err_t hid_kb_ble_send_report(const uint8_t report[HID_KB_REPORT_LEN])
{
    if (report == NULL) {
        return ESP_ERR_INVALID_ARG;
    }
    if (s_hid_dev == NULL || !s_host_connected) {
        return ESP_ERR_INVALID_STATE; /* 未连接：不阻塞、由上层决定怎么记日志 */
    }

    /* esp_hidd_dev_input_set 的 data 形参不是 const，这里必须给可写副本；
     * NimBLE 会在调用内部把数据拷进 mbuf，返回后这块栈内存即可复用。 */
    uint8_t buf[HID_KB_REPORT_LEN];
    memcpy(buf, report, sizeof(buf));

    esp_err_t err = esp_hidd_dev_input_set(s_hid_dev, 0, HID_KB_REPORT_ID_INPUT, buf, sizeof(buf));
    if (err != ESP_OK) {
        ESP_LOGD(TAG, "发送输入报告失败：%s", esp_err_to_name(err));
    }
    return err;
}
