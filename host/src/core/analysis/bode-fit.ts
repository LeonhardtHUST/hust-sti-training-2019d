/**
 * Bode 幅频曲线的稳健拟合（x64 工作站 / 浏览器）。
 *
 * 与固件端的固定邻域局部二次回归不同，这里利用 x64 的算力做三件事：
 *
 *   1. 在 log10(f) 域做自适应带宽 LOESS（局部二次回归）；
 *   2. 用留一交叉验证（LOO-CV）在若干邻域大小中选带宽，避免欠平滑/过平滑；
 *   3. 用 bisquare 稳健重加权迭代压制扫频毛刺和单点异常。
 *
 * 输出与输入点一一对应，UI 可直接把 fitDb 画在原始折线下方作为淡色趋势线。
 * 本模块不依赖 DOM / Node，可在 node:test 与浏览器中复用。
 */

export type BodeFitInput = {
  freqHz: number;
  gainDb: number;
};

export type BodeFitOptions = {
  /** 最小邻域点数，默认 5（二次多项式至少需要 5 个点比较稳）。 */
  minSpan?: number;
  /** 最大邻域点数，默认取 n × 0.75。 */
  maxSpan?: number;
  /** bisquare 稳健重加权次数，默认 3。 */
  robustIterations?: number;
};

export type BodeFitResult = {
  /** log10(freqHz)，已按频率升序。 */
  xLog: number[];
  /** 原始增益，已按频率升序。 */
  gainDb: number[];
  /** 拟合增益，与 gainDb 同索引。 */
  fitDb: number[];
  /** 交叉验证选出的邻域点数。 */
  span: number;
};

/** tricube 权重，距离归一化到 [0, 1)。 */
function tricube(distance: number): number {
  if (!(distance < 1)) {
    return 0;
  }
  const base = 1 - distance * distance * distance;
  return base * base * base;
}

/**
 * 3×3 线性方程求解（列主元高斯-约当）。
 * 返回 null 表示矩阵奇异，调用者退回加权均值。
 */
function solve3(matrix: number[][], rhs: number[]): [number, number, number] | null {
  for (let col = 0; col < 3; col += 1) {
    let pivot = col;
    for (let row = col + 1; row < 3; row += 1) {
      if (Math.abs(matrix[row]![col]!) > Math.abs(matrix[pivot]![col]!)) {
        pivot = row;
      }
    }

    if (Math.abs(matrix[pivot]![col]!) < 1e-12) {
      return null;
    }

    if (pivot !== col) {
      const rowSwap = matrix[col]!;
      matrix[col] = matrix[pivot]!;
      matrix[pivot] = rowSwap;
      const valueSwap = rhs[col]!;
      rhs[col] = rhs[pivot]!;
      rhs[pivot] = valueSwap;
    }

    const divisor = matrix[col]![col]!;
    for (let k = col; k < 3; k += 1) {
      matrix[col]![k] = matrix[col]![k]! / divisor;
    }
    rhs[col] = rhs[col]! / divisor;

    for (let row = 0; row < 3; row += 1) {
      if (row === col) {
        continue;
      }
      const factor = matrix[row]![col]!;
      if (factor === 0) {
        continue;
      }
      for (let k = col; k < 3; k += 1) {
        matrix[row]![k] = matrix[row]![k]! - factor * matrix[col]![k]!;
      }
      rhs[row] = rhs[row]! - factor * rhs[col]!;
    }
  }

  return [rhs[0]!, rhs[1]!, rhs[2]!];
}

/**
 * 在 target 处做一次局部二次拟合。
 *
 * @param skipIndex 交叉验证时跳过自身；正常拟合传 -1
 */
function localFit(
  x: number[],
  y: number[],
  robust: number[],
  target: number,
  span: number,
  skipIndex: number,
): number {
  const count = x.length;
  const half = Math.floor(span / 2);
  let lo = Math.max(0, target - half);
  let hi = lo + span - 1;
  if (hi >= count) {
    hi = count - 1;
    lo = Math.max(0, hi - (span - 1));
  }

  const center = x[target]!;
  const radius = Math.max(center - x[lo]!, x[hi]! - center);
  if (!(radius > 0)) {
    return y[target]!;
  }

  let s0 = 0;
  let s1 = 0;
  let s2 = 0;
  let s3 = 0;
  let s4 = 0;
  let t0 = 0;
  let t1 = 0;
  let t2 = 0;

  for (let index = lo; index <= hi; index += 1) {
    if (index === skipIndex) {
      continue;
    }

    const distance = Math.abs(x[index]! - center) / radius;
    const weight = tricube(distance) * robust[index]!;
    if (!(weight > 0)) {
      continue;
    }

    const u = (x[index]! - center) / radius;
    const u2 = u * u;
    s0 += weight;
    s1 += weight * u;
    s2 += weight * u2;
    s3 += weight * u2 * u;
    s4 += weight * u2 * u2;

    const wy = weight * y[index]!;
    t0 += wy;
    t1 += wy * u;
    t2 += wy * u2;
  }

  if (!(s0 > 0)) {
    return y[target]!;
  }

  const matrix = [
    [s0, s1, s2],
    [s1, s2, s3],
    [s2, s3, s4],
  ];
  // 极小正则项，避免重复频点或极端权重导致奇异。
  matrix[0]![0] = matrix[0]![0]! + 1e-9;
  matrix[1]![1] = matrix[1]![1]! + 1e-9;
  matrix[2]![2] = matrix[2]![2]! + 1e-9;

  const solution = solve3(matrix, [t0, t1, t2]);
  return solution === null ? t0 / s0 : solution[0];
}

function fitAll(
  x: number[],
  y: number[],
  robust: number[],
  span: number,
): number[] {
  const output = new Array<number>(x.length);
  for (let index = 0; index < x.length; index += 1) {
    output[index] = localFit(x, y, robust, index, span, -1);
  }
  return output;
}

function median(values: number[]): number {
  if (values.length === 0) {
    return 0;
  }
  const ordered = values.slice().sort((left, right) => left - right);
  const middle = Math.floor(ordered.length / 2);
  return ordered.length % 2 === 0
    ? 0.5 * (ordered[middle - 1]! + ordered[middle]!)
    : ordered[middle]!;
}

/** 留一交叉验证：同时返回 RMSE 与均值标准误，供 one-SE 规则选带宽。 */
function crossValidationStats(
  x: number[],
  y: number[],
  span: number,
): { rmse: number; standardError: number } {
  const ones = new Array<number>(x.length).fill(1);
  const residuals = new Array<number>(x.length);

  for (let index = 0; index < x.length; index += 1) {
    const prediction = localFit(x, y, ones, index, span, index);
    residuals[index] = y[index]! - prediction;
  }

  const mean = residuals.reduce((sum, value) => sum + value, 0) / x.length;
  let squaredError = 0;
  let variance = 0;
  for (const residual of residuals) {
    squaredError += residual * residual;
    variance += (residual - mean) * (residual - mean);
  }

  const denominator = Math.max(1, x.length - 1);
  return {
    rmse: Math.sqrt(squaredError / x.length),
    standardError: Math.sqrt(variance / denominator / x.length),
  };
}

function candidateSpans(count: number, minSpan: number, maxSpan: number): number[] {
  const fractions = [0.2, 0.3, 0.4, 0.5, 0.65];
  const spans = new Set<number>();

  for (const fraction of fractions) {
    let span = Math.round(count * fraction);
    span = Math.max(minSpan, Math.min(maxSpan, span, count));
    if (span % 2 === 0) {
      span -= 1;
    }
    if (span >= 5) {
      spans.add(span);
    }
  }

  if (spans.size === 0) {
    let span = Math.min(count, Math.max(5, count));
    if (span % 2 === 0) {
      span -= 1;
    }
    if (span >= 3) {
      spans.add(span);
    }
  }

  return [...spans].sort((left, right) => right - left);
}

/**
 * 对扫频点做稳健自适应 LOESS 拟合。
 *
 * @returns 与输入同序的有效点、原始增益和拟合增益；无可拟合点时返回空数组。
 */
export function fitBodeCurve(
  points: readonly BodeFitInput[],
  options: BodeFitOptions = {},
): BodeFitResult {
  const ordered = points
    .filter(
      (point) =>
        Number.isFinite(point.freqHz) &&
        point.freqHz > 0 &&
        Number.isFinite(point.gainDb),
    )
    .slice()
    .sort((left, right) => left.freqHz - right.freqHz);

  const count = ordered.length;
  if (count === 0) {
    return { xLog: [], gainDb: [], fitDb: [], span: 0 };
  }

  const xLog = ordered.map((point) => Math.log10(point.freqHz));
  const gainDb = ordered.map((point) => point.gainDb);

  if (count < 5) {
    return { xLog, gainDb, fitDb: gainDb.slice(), span: count };
  }

  const minSpan = Math.max(5, Math.floor(options.minSpan ?? 5));
  const maxSpan = Math.max(
    minSpan,
    Math.min(count, Math.floor(options.maxSpan ?? Math.round(count * 0.75))),
  );
  const robustIterations = Math.max(
    0,
    Math.min(5, Math.floor(options.robustIterations ?? 3)),
  );

  const spans = candidateSpans(count, minSpan, maxSpan);
  const evaluations = spans.map((span) => ({
    span,
    ...crossValidationStats(xLog, gainDb, span),
  }));
  const best = evaluations.reduce((left, right) =>
    right.rmse < left.rmse ? right : left,
  );

  // one-standard-error 规则：在最优 RMSE 的一个标准误范围内，选最大邻域
  // （即最平滑的曲线）。这比单纯取最小 CV 分数更不容易跟着高频噪声抖动。
  const threshold = best.rmse + best.standardError;
  const chosen =
    evaluations.find((evaluation) => evaluation.rmse <= threshold) ?? best;
  const chosenSpan = chosen.span;

  const robust = new Array<number>(count).fill(1);
  let fitDb = fitAll(xLog, gainDb, robust, chosenSpan);

  for (let iteration = 0; iteration < robustIterations; iteration += 1) {
    const residuals = gainDb.map((value, index) => value - fitDb[index]!);
    const medianResidual = median(residuals.map((value) => Math.abs(value)));
    if (!(medianResidual > 1e-6)) {
      break;
    }
    // 0.5 dB 下限：理想/低噪数据上残差可能接近 0，没有下限时 bisquare
    // 会把所有邻域权重压成 0，局部解退化成分段常数。
    const scale = Math.max(6 * medianResidual, 0.5);

    for (let index = 0; index < count; index += 1) {
      const normalized = residuals[index]! / scale;
      if (Math.abs(normalized) >= 1) {
        robust[index] = 0;
      } else {
        const factor = 1 - normalized * normalized;
        robust[index] = factor * factor;
      }
    }

    fitDb = fitAll(xLog, gainDb, robust, chosenSpan);
  }

  return { xLog, gainDb, fitDb, span: chosenSpan };
}
