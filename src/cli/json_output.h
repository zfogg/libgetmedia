#pragma once

#include "format_selection.h"
#include <getmedia/media.h>
#include <string>
#include <vector>

std::string cli_media_json(const getmedia_media *media,
                           const std::vector<cli_format> &formats);

std::string cli_media_json_schema();
