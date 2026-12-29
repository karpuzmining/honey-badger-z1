import { Pipe, PipeTransform } from '@angular/core';

export interface HashSuffixArgs {
  tickmark?: boolean;
  power?: number;
  hideUnit?: boolean;
  zcash?: boolean;
  fixed?: boolean;
}

@Pipe({
    name: 'hashSuffix'
})
export class HashSuffixPipe implements PipeTransform {

  public static readonly SUFFIXES = [' H/s', ' Kh/s', ' Mh/s', ' Gh/s', ' Th/s', ' Ph/s', ' Eh/s'];
  public static readonly ZCASH_SUFFIXES = [' Sol/s', ' kSol/s', ' MSol/s', ' GSol/s'];

  private static _this = new HashSuffixPipe();

  public static getPower(value: number, zcash = false): number {
    if (value == null || value <= 0 || isNaN(value)) {
      return 0;
    }
    const base = zcash ? value : value * 1_000_000_000;
    const suffixes = zcash ? HashSuffixPipe.ZCASH_SUFFIXES : HashSuffixPipe.SUFFIXES;
    const power = Math.floor(Math.log10(base) / 3);
    return Math.max(0, Math.min(power, suffixes.length - 1));
  }

  public static getSuffix(power: number, zcash = false): string {
    const suffixes = zcash ? HashSuffixPipe.ZCASH_SUFFIXES : HashSuffixPipe.SUFFIXES;
    return suffixes[power]?.trim() || (zcash ? 'Sol/s' : 'H/s');
  }

  public static transform(value: number, args?: HashSuffixArgs): string {
    return this._this.transform(value, args);
  }

  public transform(value: number, args?: HashSuffixArgs): string {
    const zcash = !!args?.zcash;
    const suffixes = zcash ? HashSuffixPipe.ZCASH_SUFFIXES : HashSuffixPipe.SUFFIXES;

    if (zcash && (value == null || !Number.isFinite(value) || value < 0)) {
      return args?.hideUnit ? '--' : '-- kSol/s';
    }
    if (zcash && args?.fixed) {
      const k = value / 1000;
      let text: string;
      if (k < 99.995) text = k.toFixed(2);
      else if (k < 999.95) text = k.toFixed(1);
      else text = k <= 99999 ? k.toFixed(0) : '--';
      return text + (args.hideUnit ? '' : ' kSol/s');
    }
    if (zcash) {
      // Keep a consistent kSol/s scale across cards, zero values and chart ticks.
      const text = (value / 1000).toLocaleString(undefined, {
        useGrouping: false,
        minimumFractionDigits: args?.tickmark ? 0 : 2,
        maximumFractionDigits: 2
      });
      return text + (args?.hideUnit ? '' : ' kSol/s');
    }

    if (value == null || value <= 0 || isNaN(value)) {
      return args?.hideUnit ? '0' : '0 H/s';
    }

    // Standard AxeOS reports GH/s; Zcash BM1746 reports Sol/s directly
    value = zcash ? value : value * 1_000_000_000;

    let power = args?.power !== undefined
      ? args.power
      : Math.floor(Math.log10(value) / 3);

    if (power < 0) {
      power = 0;
    }
    if (power >= suffixes.length) {
      power = suffixes.length - 1;
    }

    const scaledValue = value / Math.pow(1000, power);
    const suffix = args?.hideUnit ? '' : suffixes[power];

    if (args?.tickmark) {
      return scaledValue.toLocaleString(undefined, { useGrouping: false }) + suffix;
    }

    if (scaledValue < 10) {
      return scaledValue.toFixed(2) + suffix;
    } else if (scaledValue < 100) {
      return scaledValue.toFixed(1) + suffix;
    }

    return scaledValue.toFixed(0) + suffix;
  }
}
