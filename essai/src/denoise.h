// Lissage temporel adaptatif au mouvement : chaque echantillon (Y, U ou V) est moyenne
// avec son historique tant qu'il varie peu (bruit), et repris tel quel des qu'il varie
// fortement (mouvement). Aucun flou spatial : le pique de l'image est conserve.
#pragma once
#include <cstdint>
#include <vector>
#include "mask.h"

class TemporalDenoiser {
public:
    // force : 0 (desactive) a 100 (lissage maximal)
    void Apply(PixFmt fmt, uint8_t* scan0, long pitch, int w, int h, int lumaRows, int force);
    void Reset() { m_state.clear(); }
private:
    void Rows(PixFmt fmt, uint8_t* scan0, long pitch, int w, int h, int lumaRows,
              std::vector<uint8_t*>& rows, int& rowBytes, int& uvRows) const;
    std::vector<uint16_t> m_state;   // valeur lissee, 4 bits de fraction
    PixFmt m_fmt = PixFmt::Unknown; int m_w = 0, m_h = 0;
};
