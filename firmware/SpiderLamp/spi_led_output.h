#pragma once

#include <Adafruit_NeoPixel.h>
#include <driver/spi_master.h>
#include <esp_heap_caps.h>
#include <atomic>
#include "hardware_config.h"

// Encode one WS2812 bit as three SPI bits: 0 -> 100, 1 -> 110.
// At ~2.4 MHz this gives ~0.42/0.83 us high time and ~1.25 us per LED bit.
constexpr uint32_t encodeLedByte(uint8_t value) {
  uint32_t encoded = 0;
  for (int bit = 7; bit >= 0; --bit)
    encoded = (encoded << 3) | ((value & (1u << bit)) ? 0b110u : 0b100u);
  return encoded;
}
static_assert(encodeLedByte(0x00) == 0x924924u, "All-zero WS2812 waveform");
static_assert(encodeLedByte(0xff) == 0xdb6db6u, "All-one WS2812 waveform");
static_assert(encodeLedByte(0x80) == 0xd24924u, "MSB must be transmitted first");
static_assert(encodeLedByte(0x01) == 0x924926u, "LSB must be transmitted last");

// Dedicated SPI2/SPI3 hosts drive MOSI only; no external clock or CS wire.
// One entire frame fits in one DMA descriptor, so no mid-frame CPU refill is
// needed. Wi-Fi can delay starting a frame, but cannot stretch bits within it.
class SpiLedOutput {
 public:
  explicit SpiLedOutput(spi_host_device_t host) : host_(host) {}
  SpiLedOutput(const SpiLedOutput &) = delete;
  SpiLedOutput &operator=(const SpiLedOutput &) = delete;

  bool begin(uint8_t pin) {
    buffer_ = static_cast<uint8_t *>(heap_caps_calloc(
        1, kBufferBytes, MALLOC_CAP_DMA | MALLOC_CAP_INTERNAL));
    if (!buffer_) { recordError("buffer allocation", ESP_ERR_NO_MEM); return false; }
    spi_bus_config_t bus = {};
    bus.mosi_io_num = pin;
    bus.miso_io_num = -1;
    bus.sclk_io_num = -1;
    bus.quadwp_io_num = -1;
    bus.quadhd_io_num = -1;
    bus.max_transfer_sz = kBufferBytes;
    bus.flags = SPICOMMON_BUSFLAG_MASTER | SPICOMMON_BUSFLAG_MOSI;
    esp_err_t error = spi_bus_initialize(host_, &bus, SPI_DMA_CH_AUTO);
    if (error != ESP_OK) {
      recordError("bus initialization", error);
      heap_caps_free(buffer_); buffer_ = nullptr;
      return false;
    }
    spi_device_interface_config_t device = {};
    device.clock_speed_hz = 2400000;
    device.mode = 0;
    device.spics_io_num = -1;
    device.queue_size = 1;
    device.flags = SPI_DEVICE_HALFDUPLEX;
    error = spi_bus_add_device(host_, &device, &device_);
    if (error != ESP_OK) {
      recordError("device initialization", error);
      spi_bus_free(host_);
      heap_caps_free(buffer_); buffer_ = nullptr;
      return false;
    }
    int clockKhz = 0;
    spi_device_get_actual_freq(device_, &clockKhz);
    Serial.printf("LED SPI/DMA ready: GPIO %u, %u pixels, clock %d kHz\n",
                  pin, kOutputPixelCount, clockKhz);
    return true;
  }

  bool show(const Adafruit_NeoPixel &strip) {
    if (!ready()) return false;
    if (strip.numPixels() != kOutputPixelCount) {
      recordError("pixel count", ESP_ERR_INVALID_SIZE); return false;
    }
    const uint8_t *pixels = strip.getPixels(); // Native GRB byte order.
    uint8_t *destination = buffer_ + kResetBytes;
    for (size_t i = 0; i < kOutputPixelCount * 3; ++i) {
      uint32_t value = encodeLedByte(pixels[i]);
      *destination++ = uint8_t(value >> 16);
      *destination++ = uint8_t(value >> 8);
      *destination++ = uint8_t(value);
    }
    // Leading/trailing zero bytes remain zero. Each provides >300 us of reset
    // even after the ESP32 rounds the requested clock to its nearest divider.
    spi_transaction_t transaction = {};
    transaction.length = kBufferBytes * 8;
    transaction.tx_buffer = buffer_;
    esp_err_t error = spi_device_transmit(device_, &transaction);
    if (error != ESP_OK) { recordError("transmission", error); return false; }
    frames_.fetch_add(1, std::memory_order_relaxed);
    return true;
  }

  bool ready() const { return device_ != nullptr; }
  uint32_t errors() const { return errors_.load(std::memory_order_relaxed); }
  uint32_t frames() const { return frames_.load(std::memory_order_relaxed); }

 private:
  static constexpr size_t kResetBytes = 96;
  static constexpr size_t kPayloadBytes = kOutputPixelCount * 9;
  static constexpr size_t kBufferBytes = (kResetBytes * 2 + kPayloadBytes + 3) & ~size_t(3);
  static_assert(kBufferBytes <= 4092, "LED frame must fit one ESP32 DMA descriptor");
  void recordError(const char *operation, esp_err_t error) {
    uint32_t count = errors_.fetch_add(1, std::memory_order_relaxed);
    if (count == 0 || (count % 150) == 0)
      Serial.printf("LED SPI/DMA %s failed: %s\n", operation, esp_err_to_name(error));
  }
  spi_host_device_t host_;
  spi_device_handle_t device_ = nullptr;
  uint8_t *buffer_ = nullptr;
  std::atomic<uint32_t> errors_{0}, frames_{0};
};
