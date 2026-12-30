#include "system/i2c_bus.h"

#include "driver/i2c_master.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "hal/usb_serial_jtag_ll.h"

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

struct Bus {
  i2c_port_num_t port;
  gpio_num_t sda;
  gpio_num_t scl;
  i2c_master_bus_handle_t handle;
  SemaphoreHandle_t lock; // guards devices, and keeps a probe and a reset of the bus apart
  Device devices[kMaxDevices];
  size_t device_count;
};

Bus s_buses[] = {
    {I2C_NUM_0, I2C_SDA, I2C_SCL, nullptr, nullptr, {}, 0},
    {I2C_NUM_1, I2C2_SDA, I2C2_SCL, nullptr, nullptr, {}, 0},
};

Bus &busOf(I2cBus bus) { return s_buses[(bus == I2cBus::Main) ? 0 : 1]; }

// The ESP-IDF driver keeps one handle per device address; they are created on
// first use and kept until the bus is removed.
i2c_master_dev_handle_t device(Bus &bus, uint8_t address)
{
  if (bus.handle == nullptr) {
    return nullptr;
  }
  i2c_master_dev_handle_t handle = nullptr;
  xSemaphoreTake(bus.lock, portMAX_DELAY);
  for (size_t i = 0; i < bus.device_count; i++) {
    if (bus.devices[i].address == address) {
      handle = bus.devices[i].handle;
    }
  }
  if (handle == nullptr && bus.device_count < kMaxDevices) {
    i2c_device_config_t cfg = {};
    cfg.dev_addr_length = I2C_ADDR_BIT_LEN_7;
    cfg.device_address  = address;
    cfg.scl_speed_hz    = kSpeedHz;
    if (i2c_master_bus_add_device(bus.handle, &cfg, &handle) == ESP_OK) {
      bus.devices[bus.device_count++] = {address, handle};
    } else {
      handle = nullptr;
    }
  }
  xSemaphoreGive(bus.lock);
  return handle;
}

} // namespace

esp_err_t i2cBusInit(I2cBus id)
{
  Bus &bus = busOf(id);
  if (bus.handle != nullptr) {
    return ESP_OK;
  }
  if (bus.lock == nullptr) {
    bus.lock = xSemaphoreCreateMutex();
    if (bus.lock == nullptr) {
      return ESP_ERR_NO_MEM;
    }
  }
  i2c_master_bus_config_t cfg = {};
  cfg.i2c_port                     = bus.port;
  cfg.sda_io_num                   = bus.sda;
  cfg.scl_io_num                   = bus.scl;
  cfg.clk_source                   = I2C_CLK_SRC_DEFAULT;
  cfg.glitch_ignore_cnt            = 7;
  cfg.flags.enable_internal_pullup = 1; // on top of the board pull-ups, as today
  return i2c_new_master_bus(&cfg, &bus.handle);
}

void i2cBusReleaseAirSensor(void)
{
  Bus &bus = busOf(I2cBus::AirSensor);
  if (bus.handle == nullptr) {
    return;
  }
  xSemaphoreTake(bus.lock, portMAX_DELAY);
  for (size_t i = 0; i < bus.device_count; i++) {
    i2c_master_bus_rm_device(bus.devices[i].handle);
  }
  bus.device_count = 0;
  i2c_del_master_bus(bus.handle);
  bus.handle = nullptr;
  xSemaphoreGive(bus.lock);
  // Using IO19/IO20 as GPIO disconnected the USB port from its pads.
  usb_serial_jtag_ll_phy_enable_pad(true);
}

bool i2cBusProbe(I2cBus id, uint8_t address)
{
  Bus &bus = busOf(id);
  // The driver probes at 100 kHz whatever the speed of the transfers.
  if (bus.handle == nullptr) {
    return false;
  }
  // Under the lock of the bus: a probe and i2cBusRecover() come from
  // different tasks, and the reset of the driver takes no lock of its own.
  xSemaphoreTake(bus.lock, portMAX_DELAY);
  const esp_err_t err =
      (bus.handle != nullptr) ? i2c_master_probe(bus.handle, address, kProbeTimeoutMs) : ESP_ERR_INVALID_STATE;
  xSemaphoreGive(bus.lock);
  if (err != ESP_OK && err != ESP_ERR_NOT_FOUND) {
    ESP_LOGW("I2CBUS", "probe of 0x%02X on bus %d: %s", address, id == I2cBus::Main ? 0 : 1,
             esp_err_to_name(err));
  }
  return err == ESP_OK;
}

void i2cBusRecover(I2cBus id)
{
  Bus &bus = busOf(id);
  if (bus.handle == nullptr) {
    return;
  }
  xSemaphoreTake(bus.lock, portMAX_DELAY);
  if (bus.handle != nullptr) {
    i2c_master_bus_reset(bus.handle);
  }
  xSemaphoreGive(bus.lock);
}

size_t i2cBusScan(I2cBus id, uint8_t *found, size_t max)
{
  size_t count = 0;
  for (uint8_t address = 0x08; address <= 0x77 && count < max; address++) {
    if (i2cBusProbe(id, address)) {
      found[count++] = address;
    }
  }
  return count;
}

esp_err_t i2cBusWrite(I2cBus id, uint8_t address, const uint8_t *data, size_t len)
{
  i2c_master_dev_handle_t dev = device(busOf(id), address);
  return (dev != nullptr) ? i2c_master_transmit(dev, data, len, kTimeoutMs) : ESP_ERR_INVALID_STATE;
}

esp_err_t i2cBusRead(I2cBus id, uint8_t address, uint8_t *data, size_t len)
{
  i2c_master_dev_handle_t dev = device(busOf(id), address);
  return (dev != nullptr) ? i2c_master_receive(dev, data, len, kTimeoutMs) : ESP_ERR_INVALID_STATE;
}

esp_err_t i2cBusWriteRead(I2cBus id, uint8_t address, const uint8_t *out, size_t out_len,
                          uint8_t *in, size_t in_len)
{
  i2c_master_dev_handle_t dev = device(busOf(id), address);
  return (dev != nullptr) ? i2c_master_transmit_receive(dev, out, out_len, in, in_len, kTimeoutMs)
                          : ESP_ERR_INVALID_STATE;
}
