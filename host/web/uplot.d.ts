/**
 * uPlot 的最小全局类型声明。
 *
 * 页面通过 /vendor/uplot.js（IIFE）加载，挂到 window.uPlot；服务器不提供
 * npm 包的 .d.ts 给浏览器。这里只声明 UI 实际用到的选项与实例方法。
 */

type UPlotDataValue = number | null;
type UPlotAlignedData = UPlotDataValue[][];

interface UPlotSize {
  width: number;
  height: number;
}

interface UPlotPointsOptions {
  show?: boolean;
  size?: number;
  fill?: string;
  stroke?: string;
}

interface UPlotSeries {
  label?: string;
  stroke?: string;
  width?: number;
  dash?: number[];
  fill?: string;
  spanGaps?: boolean;
  points?: UPlotPointsOptions;
  value?: (
    self: UPlot,
    rawValue: UPlotDataValue,
    seriesIdx: number | null,
  ) => string | number | null;
}

interface UPlotGridOptions {
  stroke?: string;
  width?: number;
  dash?: number[];
}

interface UPlotTicksOptions {
  stroke?: string;
  width?: number;
  size?: number;
}

interface UPlotAxis {
  stroke?: string;
  font?: string;
  label?: string;
  labelFont?: string;
  labelSize?: number;
  size?: number;
  gap?: number;
  space?: number;
  grid?: UPlotGridOptions;
  ticks?: UPlotTicksOptions;
  values?: (
    self: UPlot,
    splits: number[],
    axisIdx: number,
  ) => Array<string | number | null>;
  splits?: (
    self: UPlot,
    axisIdx: number,
    scaleMin: number,
    scaleMax: number,
  ) => number[] | null;
}

interface UPlotScale {
  time?: boolean;
  auto?: boolean;
  range?: (self: UPlot, min: number, max: number) => [number, number];
}

interface UPlotCursor {
  show?: boolean;
  drag?: {
    x?: boolean;
    y?: boolean;
    setScale?: boolean;
    uni?: boolean;
  };
}

interface UPlotLegend {
  show?: boolean;
  live?: boolean;
}

interface UPlotOptions {
  width: number;
  height: number;
  padding?: number[];
  cursor?: UPlotCursor;
  legend?: UPlotLegend;
  scales?: {
    x?: UPlotScale;
    y?: UPlotScale;
  };
  axes?: UPlotAxis[];
  series: UPlotSeries[];
  hooks?: {
    draw?: Array<(self: UPlot) => void>;
  };
}

interface UPlot {
  readonly width: number;
  setData(data: UPlotAlignedData): void;
  setSize(size: UPlotSize): void;
  setScale(scaleKey: string, limits: { min: number; max: number }): void;
  destroy(): void;
}

interface UPlotConstructor {
  new (
    options: UPlotOptions,
    data: UPlotAlignedData,
    target: HTMLElement,
  ): UPlot;
}

declare const uPlot: UPlotConstructor;
