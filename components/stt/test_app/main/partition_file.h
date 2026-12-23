#pragma once
#include "esp_err.h"

// Makes the partition `label` readable as the file /part/<label>, to test streaming from
// a file on a board without a card.
esp_err_t partition_file_register(const char *label);
