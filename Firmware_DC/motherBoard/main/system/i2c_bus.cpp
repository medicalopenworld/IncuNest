#include "system/i2c_bus.h"

#include "driver/i2c_master.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#include "config/board.h"

namespace {

constexpr uint32_t kSpeedHz   = 10000; // DEFAULT_I2C_SPEED of the current firmware
constexpr int kTimeoutMs      = 100;
constexpr int kProbeTimeoutMs = 20;
constexpr size_t kMaxDevices  = 8;

struct Device {
  uint8_t address;
  i2c_master_dev_handle_t handle;
};

i2c_master_bus_handle_t s_bus = nullptr;
SemaphoreHandle_t s_lock      = nullptr; // guards s_devices
Device s_devices[kMaxDevices];
size_t s_device_count = 0;

// The ESP-IDF driver keeps one handle per device address; they are created on
// first use and kept for good.
i2c_master_dev_handle_t device(uint8_t address)
{
  if (s_bus == nullptr) {
    return nullptr;
  }
  i2c_master_dev_handle_t handle = nullptr;
  xSemaphoreTake(s_lock, portMAX_DELAY);
  for (size_t i = 0; i < s_device_count; i++) {
    if (s_devices[i].address == address) {
      handle = s_devices[i].handle;
    }
  }
  if (handle == nullptr && s_device_count < kMaxDevices) {
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.device_address  = address;
    cfg.scl_speed_hz    = kSpeedHz;
    if (i2c_master_bus_add_device(s_bus, &cfg, &handle) == ESP_OK) {
      s_devices[s_device_count++] = {address, handle};
    } else {
      handle = nullptr;
    }
  }
  xSemaphoreGive(s_lock);
  return handle;
}

} // namespace

esp_err_t i2cMainInit(void)
{
  if (s_bus != nullptr) {
    return ESP_OK;
  }
  s_lock = xSemaphoreCreateMutex();
  if (s_lock == nullptr) {
    return ESP_ERR_NO_MEM;
  }
  i2c_master_bus_config_t cfg = {};
  cfg.i2c_port                     = I2C_NUM_0;
  cfg.sda_io_num                   = I2C_SDA;
  cfg.scl_io_num                   = I2C_SCL;
  cfg.clk_source                   = I2C_CLK_SRC_DEFAULT;
  cfg.glitch_ignore_cnt            = 7;
  cfg.flags.enable_internal_pullup = 1; // on top of the board pull-ups, as today
  return i2c_new_master_bus(&cfg, &s_bus);
}

bool i2cMainProbe(uint8_t address)
{
  // The driver probes at 100 kHz whatever the speed of the transfers.
  return s_bus != nullptr && i2c_master_probe(s_bus, address, kProbeTimeoutMs) == ESP_OK;
}

size_t i2cMainScan(uint8_t *found, size_t max)
{
  size_t count = 0;
  for (uint8_t address = 0x08; address <= 0x77 && count < max; address++) {
    if (i2cMainProbe(address)) {
      found[count++] = address;
    }
  }
  return count;
}

esp_err_t i2cMainWrite(uint8_t address, const uint8_t *data, size_t len)
{
  i2c_master_dev_handle_t dev = device(address);
  return (dev != nullptr) ? i2c_master_transmit(dev, data, len, kTimeoutMs) : ESP_ERR_INVALID_STATE;
}

esp_err_t i2cMainRead(uint8_t address, uint8_t *data, size_t len)
{
  i2c_master_dev_handle_t dev = device(address);
  return (dev != nullptr) ? i2c_master_receive(dev, data, len, kTimeoutMs) : ESP_ERR_INVALID_STATE;
}

esp_err_t i2cMainWriteRead(uint8_t address, const uint8_t *out, size_t out_len, uint8_t *in,
                           size_t in_len)
{
  i2c_master_dev_handle_t dev = device(address);
  return (dev != nullptr) ? i2c_master_transmit_receive(dev, out, out_len, in, in_len, kTimeoutMs)
                          : ESP_ERR_INVALID_STATE;
}
