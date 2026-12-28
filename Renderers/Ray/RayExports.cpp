/**
 * @file RayExports.cpp
 * @brief DLL export entry points for the Ray renderer plugin.
 *
 * The engine's RendererLoader resolves them at runtime via
 * LoadLibrary / GetProcAddress (or dlopen / dlsym).
 */

#include "RayRenderer.hpp"

ECHELON_EXPORT_RENDERER(Echelon::RayRenderer)
