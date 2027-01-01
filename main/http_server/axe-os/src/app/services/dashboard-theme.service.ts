import { Injectable } from '@angular/core';
import { BehaviorSubject, Observable } from 'rxjs';
import { ThemeService } from './theme.service';

export type DashboardTheme = 'standard' | 'milspec' | 'classic';

export const DASHBOARD_THEME_KEY = 'hb-dashboard-theme';
export const MILSPEC_EMBLEM = 'assets/hb/milspec-emblem.webp';
export const MILSPEC_HERO = 'assets/hb/milspec-hero.webp';

function isDashboardTheme(value: unknown): value is DashboardTheme {
  return value === 'standard' || value === 'milspec' || value === 'classic';
}

export function isClassicTheme(): boolean {
  return typeof document !== 'undefined' && document.documentElement.getAttribute('data-theme') === 'classic';
}

/**
 * Dashboard look: standard, milspec, or classic (the dashboard before the restyle).
 * The choice is stored on the device through /api/theme (dashboardTheme), so it is
 * shared by every browser. A local copy is kept so the right theme is applied
 * before the first paint on the next load.
 */
@Injectable({
  providedIn: 'root'
})
export class DashboardThemeService {
  private readonly subject: BehaviorSubject<DashboardTheme>;
  readonly theme$: Observable<DashboardTheme>;
  private userChanged = false;
  private lastSettings: any = null;

  constructor(private themeService: ThemeService) {
    this.subject = new BehaviorSubject<DashboardTheme>(DashboardThemeService.readStored());
    this.theme$ = this.subject.asObservable();
    this.apply(this.subject.value);

    this.themeService.getThemeSettings().subscribe(settings => {
      if (settings) {
        this.lastSettings = { ...(this.lastSettings || {}), ...settings };
      }
      const remote = (settings as any)?.dashboardTheme;
      if (this.userChanged || !isDashboardTheme(remote)) {
        return;
      }
      const previous = this.subject.value;
      this.store(remote);
      if (this.needsReload(previous, remote)) {
        window.location.reload();
        return;
      }
      if (remote !== previous) {
        this.subject.next(remote);
      }
      this.apply(remote);
    });
  }

  get theme(): DashboardTheme {
    return this.subject.value;
  }

  get isMilspec(): boolean {
    return this.subject.value === 'milspec';
  }

  get isClassic(): boolean {
    return this.subject.value === 'classic';
  }

  static readStored(): DashboardTheme {
    try {
      const stored = localStorage.getItem(DASHBOARD_THEME_KEY);
      return isDashboardTheme(stored) ? stored : 'standard';
    } catch (_) {
      return 'standard';
    }
  }

  setTheme(theme: DashboardTheme) {
    if (!isDashboardTheme(theme)) {
      return;
    }
    this.userChanged = true;
    const previous = this.subject.value;
    const reload = this.needsReload(previous, theme);
    if (!reload) {
      this.subject.next(theme);
      this.apply(theme);
      this.store(theme);
    }

    const payload: any = { dashboardTheme: theme };
    if (this.lastSettings?.colorScheme) {
      payload.colorScheme = this.lastSettings.colorScheme;
    }
    if (this.lastSettings?.primaryColor) {
      payload.primaryColor = this.lastSettings.primaryColor;
    }
    this.themeService.saveThemeSettings(payload).subscribe({
      next: () => {
        if (reload) {
          this.store(theme);
          this.apply(theme);
          window.location.reload();
        }
      },
      error: (error) => console.error('Error saving dashboard theme:', error)
    });
  }

  // Classic has its own grid and chart setup, so recreate the dashboard when
  // switching into or out of it.
  private needsReload(previous: DashboardTheme, next: DashboardTheme): boolean {
    return previous !== next && (previous === 'classic' || next === 'classic');
  }

  private apply(theme: DashboardTheme) {
    const root = document.documentElement;
    root.setAttribute('data-theme', theme);
    let icon = document.querySelector<HTMLLinkElement>('link[rel="icon"]');
    if (!icon) {
      icon = document.createElement('link');
      icon.rel = 'icon';
      document.head.appendChild(icon);
    }
    if (theme === 'milspec') {
      icon.type = 'image/webp';
      icon.href = MILSPEC_EMBLEM;
    } else {
      icon.type = 'image/x-icon';
      icon.href = 'favicon.ico';
    }
  }

  private store(theme: DashboardTheme) {
    try {
      localStorage.setItem(DASHBOARD_THEME_KEY, theme);
    } catch (_) { }
  }
}
