if(CONFIG_INCUNEST_DC_BENCH_NET)
  set(srcs "bench_http.c" "bench_log.c" "bench_net.c")
else()
  set(srcs "bench_disabled.c")
endif()

idf_component_register(
  SRCS ${srcs}
  INCLUDE_DIRS "include"
  PRIV_REQUIRES
    incunest_dc_diag
    app_update
    esp_app_format
    esp_event
    esp_http_server
    esp_hw_support
    esp_netif
    esp_partition
    esp_system
    esp_timer
    esp_wifi
    espcoredump
    heap
    log
    nvs_flash
)
