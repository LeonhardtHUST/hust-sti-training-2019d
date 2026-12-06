/**
 * @file    bode_fit.c
 * @brief   局部二次稳健回归（固定邻域 LOESS），面向 G474 的无动态内存实现。
 *
 * 数学要点：
 *   - 对每个目标频点 x_i，取左右共 span 个邻居，半径 h 取到最远邻居的距离；
 *   - 邻居权重 w_j = tricube(|x_j - x_i| / h)，在归一化坐标
 *     u_j = (x_j - x_i) / h 上解 3×3 加权最小二乘；
 *   - 二次多项式在 u = 0 处的截距就是 x_i 处的拟合值；
 *   - 第一轮后按残差的 6×MAD 做 bisquare 重加权，压掉单点尖峰/毛刺；
 *   - 归一化坐标让 3×3 正规方程的条件数保持在可控范围。
 *
 * 不对 x 的等距性做假设：扫频点通常等距于 log10(f)，但丢点后本实现仍可用。
 */

#include <math.h>
#include <stdbool.h>
#include <stddef.h>

#include "bode_fit.h"

/** @brief 残差与稳健权重缓存；只在主循环使用，故用静态区避免占栈。 */
static float s_residual[BODE_FIT_MAX_POINTS];
static float s_robust[BODE_FIT_MAX_POINTS];

/** @brief tricube 权重：|d| ≥ h 时归零。 */
static float tricube_weight(float distance, float radius)
{
    if (!(radius > 0.0f)) {
        return 1.0f;
    }
    const float t = distance / radius;
    if (t >= 1.0f) {
        return 0.0f;
    }
    const float u = 1.0f - (t * t * t);
    return u * u * u;
}

/**
 * @brief 3×3 线性方程求解（列主元高斯-约当）。
 * @return false 表示矩阵奇异；调用者退回加权均值。
 */
static bool solve3(float matrix[3][3], float rhs[3], float solution[3])
{
    for (uint32_t col = 0u; col < 3u; col++) {
        uint32_t pivot = col;
        for (uint32_t row = col + 1u; row < 3u; row++) {
            if (fabsf(matrix[row][col]) > fabsf(matrix[pivot][col])) {
                pivot = row;
            }
        }

        if (fabsf(matrix[pivot][col]) < 1e-9f) {
            return false;
        }

        if (pivot != col) {
            for (uint32_t k = col; k < 3u; k++) {
                const float temp = matrix[col][k];
                matrix[col][k] = matrix[pivot][k];
                matrix[pivot][k] = temp;
            }
            const float temp = rhs[col];
            rhs[col] = rhs[pivot];
            rhs[pivot] = temp;
        }

        const float divisor = matrix[col][col];
        for (uint32_t k = col; k < 3u; k++) {
            matrix[col][k] /= divisor;
        }
        rhs[col] /= divisor;

        for (uint32_t row = 0u; row < 3u; row++) {
            if (row == col) {
                continue;
            }
            const float factor = matrix[row][col];
            if (factor == 0.0f) {
                continue;
            }
            for (uint32_t k = col; k < 3u; k++) {
                matrix[row][k] -= factor * matrix[col][k];
            }
            rhs[row] -= factor * rhs[col];
        }
    }

    solution[0] = rhs[0];
    solution[1] = rhs[1];
    solution[2] = rhs[2];
    return true;
}

/**
 * @brief 在目标索引处做一次局部二次拟合。
 * @param skip_index 交叉验证时跳过自身；正常拟合传 UINT32_MAX
 * @return 目标点拟合值
 */
static float local_quadratic_fit(const float *x, const float *y, uint32_t count,
                                 uint32_t target, uint32_t span,
                                 const float *robust, uint32_t skip_index)
{
    uint32_t left = span / 2u;
    uint32_t lo = (target > left) ? (target - left) : 0u;
    uint32_t hi = lo + span - 1u;

    if (hi >= count) {
        hi = count - 1u;
        lo = (hi >= (span - 1u)) ? (hi - (span - 1u)) : 0u;
    }

    const float center = x[target];
    float radius = x[hi] - center;
    const float left_radius = center - x[lo];
    if (left_radius > radius) {
        radius = left_radius;
    }

    if (!(radius > 0.0f)) {
        return y[target];
    }

    float s0 = 0.0f;
    float s1 = 0.0f;
    float s2 = 0.0f;
    float s3 = 0.0f;
    float s4 = 0.0f;
    float t0 = 0.0f;
    float t1 = 0.0f;
    float t2 = 0.0f;

    for (uint32_t index = lo; index <= hi; index++) {
        if (index == skip_index) {
            continue;
        }

        const float u = (x[index] - center) / radius;
        const float weight =
            tricube_weight(fabsf(x[index] - center), radius) *
            ((robust != NULL) ? robust[index] : 1.0f);
        if (!(weight > 0.0f)) {
            continue;
        }

        const float u2 = u * u;
        s0 += weight;
        s1 += weight * u;
        s2 += weight * u2;
        s3 += weight * u2 * u;
        s4 += weight * u2 * u2;

        const float wy = weight * y[index];
        t0 += wy;
        t1 += wy * u;
        t2 += wy * u2;
    }

    if (!(s0 > 0.0f)) {
        return y[target];
    }

    float matrix[3][3] = {
        {s0, s1, s2},
        {s1, s2, s3},
        {s2, s3, s4},
    };
    float rhs[3] = {t0, t1, t2};
    float solution[3];

    /* 极小的对角正则项：几乎不改变结果，但避免重复 x 或权重极端时奇异。 */
    matrix[0][0] += 1e-6f;
    matrix[1][1] += 1e-6f;
    matrix[2][2] += 1e-6f;

    if (!solve3(matrix, rhs, solution)) {
        return t0 / s0;
    }
    return solution[0];
}

/** @brief 把数组复制到 s_robust 后做插入排序，返回中位数。 */
static float median_absolute_residual(uint32_t count)
{
    for (uint32_t index = 0u; index < count; index++) {
        s_robust[index] = fabsf(s_residual[index]);
    }

    for (uint32_t index = 1u; index < count; index++) {
        const float value = s_robust[index];
        uint32_t position = index;
        while ((position > 0u) && (s_robust[position - 1u] > value)) {
            s_robust[position] = s_robust[position - 1u];
            position--;
        }
        s_robust[position] = value;
    }

    if ((count & 1u) != 0u) {
        return s_robust[count / 2u];
    }
    return 0.5f * (s_robust[count / 2u - 1u] + s_robust[count / 2u]);
}

uint32_t bode_fit_smooth(const float *x, const float *y, uint32_t count,
                         uint32_t span, uint32_t robust_iters, float *out)
{
    if ((x == NULL) || (y == NULL) || (out == NULL) || (count == 0u) ||
        (count > BODE_FIT_MAX_POINTS)) {
        return 0u;
    }

    if (count < 3u) {
        for (uint32_t index = 0u; index < count; index++) {
            out[index] = y[index];
        }
        return count;
    }

    if (span < 3u) {
        span = 3u;
    }
    if (span > count) {
        span = count;
    }
    if ((span & 1u) == 0u) {
        span--;
    }
    if (span < 3u) {
        span = 3u;
    }

    if (robust_iters > 3u) {
        robust_iters = 3u;
    }

    for (uint32_t index = 0u; index < count; index++) {
        s_robust[index] = 1.0f;
        out[index] = y[index];
    }

    for (uint32_t pass = 0u; pass <= robust_iters; pass++) {
        for (uint32_t index = 0u; index < count; index++) {
            out[index] = local_quadratic_fit(x, y, count, index, span, s_robust,
                                             UINT32_MAX);
        }

        if (pass >= robust_iters) {
            break;
        }

        float max_residual = 0.0f;
        for (uint32_t index = 0u; index < count; index++) {
            s_residual[index] = y[index] - out[index];
            const float magnitude = fabsf(s_residual[index]);
            if (magnitude > max_residual) {
                max_residual = magnitude;
            }
        }

        if (max_residual <= 1e-6f) {
            break;
        }

        const float median = median_absolute_residual(count);
        if (!(median > 1e-6f)) {
            break;
        }
        /* 0.5 dB 下限：理想/低噪数据上残差接近 0，没有下限时 bisquare
         * 会把邻域权重压成 0，局部解退化成不连续的常数段。 */
        float scale = 6.0f * median;
        if (scale < 0.5f) {
            scale = 0.5f;
        }

        for (uint32_t index = 0u; index < count; index++) {
            const float normalized = s_residual[index] / scale;
            if (fabsf(normalized) >= 1.0f) {
                s_robust[index] = 0.0f;
            } else {
                const float factor = 1.0f - (normalized * normalized);
                s_robust[index] = factor * factor;
            }
        }
    }

    return span;
}
