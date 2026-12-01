#pragma once

#include <memory>
#include "Image.h"

// loads pbm, pgm and ppm files
std::unique_ptr<image::IImage> anymap_load(const char* filename);

std::vector<uint32_t> anymap_get_export_formats(const char* extension);

void anymap_save(const char* filename, const image::IImage* image, uint32_t format);
