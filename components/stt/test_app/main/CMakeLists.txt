idf_component_register(SRCS stt_test_main.c partition_file.c kernel_test.cpp
                       PRIV_INCLUDE_DIRS ../../engine/tlib_ops/inc
                       PRIV_REQUIRES stt esp_partition esp_timer esp_psram fatfs sdmmc vfs spi_flash)
