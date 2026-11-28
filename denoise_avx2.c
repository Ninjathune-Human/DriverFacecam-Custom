/* denoise_avx2.c - noyau du lissage en AVX2, identique a dn_kernel_ref : meme calcul exact sur 16 bits
   que denoise_sse2.c (voir ses bornes), 32 echantillons par tour. Seul ce fichier contient de l'AVX2 ;
   dn_apply ne l'appelle que si dn_has_avx2() (denoise.c, compile sans AVX). */
#include "denoise.h"
#if defined(__clang__)
#pragma clang attribute push(__attribute__((target("avx2"))), apply_to = function)
#elif defined(__GNUC__)
#pragma GCC target("avx2")
#endif
#if defined(_MSC_VER)
/* C4752 conseille /arch:AVX : sans objet ici, le noyau n'est appele qu'apres verification du processeur */
#pragma warning(disable : 4752)
#endif
#include <immintrin.h>

typedef struct { __m256i t, k, chaut, cbas; } consts;

/* un pas sur 16 echantillons : valeur courante et valeur lissee en 1/16 de niveau -> nouvelle valeur lissee */
static __m256i pas(__m256i cur, __m256i s, const consts *q)
{
    const __m256i zero = _mm256_setzero_si256();
    __m256i d = _mm256_sub_epi16(cur, s);
    __m256i a = _mm256_max_epi16(d, _mm256_sub_epi16(zero, d));
    __m256i ex = _mm256_min_epi16(_mm256_max_epi16(_mm256_sub_epi16(a, q->t), zero), q->t);
    __m256i wq = _mm256_add_epi16(q->k, _mm256_add_epi16(_mm256_mullo_epi16(ex, q->chaut), _mm256_mulhi_epu16(ex, q->cbas)));
    __m256i bas = _mm256_mullo_epi16(d, wq), haut = _mm256_mulhi_epi16(d, wq);
    return _mm256_add_epi16(s, _mm256_add_epi16(_mm256_slli_epi16(haut, 8), _mm256_srli_epi16(bas, 8)));
}

void dn_kernel_avx2(uint8_t *p, uint16_t *s, int n, int t, int k, int c)
{
    const __m256i huit = _mm256_set1_epi16(8);
    consts q;
    q.t = _mm256_set1_epi16((short)t);
    q.k = _mm256_set1_epi16((short)k);
    q.chaut = _mm256_set1_epi16((short)(c >> 16));
    q.cbas = _mm256_set1_epi16((short)(c & 0xFFFF));
    int i = 0;
    for (; n - i >= 32; i += 32) {
        __m256i c0 = _mm256_slli_epi16(_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i *)(p + i))), 4);
        __m256i c1 = _mm256_slli_epi16(_mm256_cvtepu8_epi16(_mm_loadu_si128((const __m128i *)(p + i + 16))), 4);
        __m256i v0 = pas(c0, _mm256_loadu_si256((const __m256i *)(s + i)), &q);
        __m256i v1 = pas(c1, _mm256_loadu_si256((const __m256i *)(s + i + 16)), &q);
        _mm256_storeu_si256((__m256i *)(s + i), v0);
        _mm256_storeu_si256((__m256i *)(s + i + 16), v1);
        __m256i o = _mm256_packus_epi16(_mm256_srli_epi16(_mm256_add_epi16(v0, huit), 4),
                                        _mm256_srli_epi16(_mm256_add_epi16(v1, huit), 4));
        /* packus travaille par moitie de 128 bits : quarts 0, 2, 1, 3 remis dans l'ordre */
        _mm256_storeu_si256((__m256i *)(p + i), _mm256_permute4x64_epi64(o, 0xD8));
    }
    _mm256_zeroupper();                                           /* pas de penalite AVX / SSE ensuite */
    if (i < n) dn_kernel_ref(p + i, s + i, n - i, t, k, c);       /* reste : reference scalaire */
}

#if defined(__clang__)
#pragma clang attribute pop
#endif
