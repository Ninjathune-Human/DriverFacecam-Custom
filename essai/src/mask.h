// Masquage des pixels chauds : remplace une petite zone carree autour de chaque
// pixel defectueux par une interpolation depuis les pixels qui l'entourent.
// Code pur (sans Windows) pour pouvoir le tester hors du PC.
#pragma once
#include <cstdint>
#include <vector>

struct Defect { int x, y, r; };          // coordonnees dans l'image de reference

enum class PixFmt { NV12, YUY2, UYVY, RGB32, Unknown };

// Defauts mesures le 28/11/2026, objectif couvert, zoom 120 %, image 1920x1080.
std::vector<Defect> DefaultDefects();
static const int kRefW = 1920, kRefH = 1080;

// Applique le masquage sur une image en memoire.
// scan0 : premiere ligne, pitch : octets par ligne (Y pour NV12),
// lumaRows : nombre de lignes du plan Y alloue (NV12 seulement, >= h).
void MaskFrame(PixFmt fmt, uint8_t* scan0, long pitch, int w, int h, int lumaRows,
               const std::vector<Defect>& defects);
