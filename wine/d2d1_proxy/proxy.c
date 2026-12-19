/* Wine 9.0 の d2d1.dll に無い D2D1ComputeMaximumScaleFactor (序数 12) だけを足し、
   ほかは d2d1_wine.dll (= Wine 本来の d2d1.dll の写し) へそのまま転送する。 */
#include <math.h>
typedef struct { float m11, m12, m21, m22, dx, dy; } MATRIX_3X2;
/* 2x2 の部分の最大特異値 = 一番大きく伸びる倍率。 */
__declspec(dllexport) float __stdcall D2D1ComputeMaximumScaleFactor(const MATRIX_3X2 *m) {
    const float a = m->m11, b = m->m12, c = m->m21, d = m->m22;
    const float s = a * a + b * b + c * c + d * d;
    const float det = a * d - b * c;
    float inner = s * s - 4.0f * det * det;
    if (inner < 0.0f) inner = 0.0f;
    return sqrtf((s + sqrtf(inner)) * 0.5f);
}
