/* denoise_sse2.c - noyau du lissage en SSE2 (tout processeur x64), identique a dn_kernel_ref.
   Calcul exact sur 16 bits pour s de 0 a 4080 et les parametres d'une force de 0 a 100 :
   - cur et s tiennent dans 0..4080, d dans -4080..4080, ex dans 0..t (t <= 160) ;
   - c < 2^17 et ex >= 0 : (ex * c) >> 16 = ex * (c >> 16) + ((ex * (c & 0xFFFF)) >> 16),
     second terme donne par la moitie haute non signee du produit 16 bits (_mm_mulhi_epu16) ;
   - wq <= 256 : d * wq = haut * 65536 + bas (haut signe, bas non signe), donc
     (d * wq) >> 8 = haut * 256 + (bas >> 8), qui tient sur 16 bits signes (|.| <= 4080). */
#include <emmintrin.h>
#include "denoise.h"

typedef struct { __m128i t, k, chaut, cbas; } consts;

/* un pas sur 8 echantillons : valeur courante et valeur lissee en 1/16 de niveau -> nouvelle valeur lissee */
static __m128i pas(__m128i cur, __m128i s, const consts *q)
{
    const __m128i zero = _mm_setzero_si128();
    __m128i d = _mm_sub_epi16(cur, s);
    __m128i a = _mm_max_epi16(d, _mm_sub_epi16(zero, d));
    __m128i ex = _mm_min_epi16(_mm_max_epi16(_mm_sub_epi16(a, q->t), zero), q->t);
    __m128i wq = _mm_add_epi16(q->k, _mm_add_epi16(_mm_mullo_epi16(ex, q->chaut), _mm_mulhi_epu16(ex, q->cbas)));
    __m128i bas = _mm_mullo_epi16(d, wq), haut = _mm_mulhi_epi16(d, wq);
    return _mm_add_epi16(s, _mm_add_epi16(_mm_slli_epi16(haut, 8), _mm_srli_epi16(bas, 8)));
}

void dn_kernel_sse2(uint8_t *p, uint16_t *s, int n, int t, int k, int c)
{
    const __m128i zero = _mm_setzero_si128(), huit = _mm_set1_epi16(8);
    consts q;
    q.t = _mm_set1_epi16((short)t);
    q.k = _mm_set1_epi16((short)k);
    q.chaut = _mm_set1_epi16((short)(c >> 16));
    q.cbas = _mm_set1_epi16((short)(c & 0xFFFF));
    int i = 0;
    for (; n - i >= 16; i += 16) {
        __m128i px = _mm_loadu_si128((const __m128i *)(p + i));
        __m128i v0 = pas(_mm_slli_epi16(_mm_unpacklo_epi8(px, zero), 4), _mm_loadu_si128((const __m128i *)(s + i)), &q);
        __m128i v1 = pas(_mm_slli_epi16(_mm_unpackhi_epi8(px, zero), 4), _mm_loadu_si128((const __m128i *)(s + i + 8)), &q);
        _mm_storeu_si128((__m128i *)(s + i), v0);
        _mm_storeu_si128((__m128i *)(s + i + 8), v1);
        __m128i o0 = _mm_srli_epi16(_mm_add_epi16(v0, huit), 4), o1 = _mm_srli_epi16(_mm_add_epi16(v1, huit), 4);
        _mm_storeu_si128((__m128i *)(p + i), _mm_packus_epi16(o0, o1));
    }
    if (i < n) dn_kernel_ref(p + i, s + i, n - i, t, k, c);       /* reste : reference scalaire */
}
