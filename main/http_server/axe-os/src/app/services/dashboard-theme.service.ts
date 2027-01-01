import { Injectable } from '@angular/core';
import { BehaviorSubject, Observable } from 'rxjs';
import { ThemeService } from './theme.service';

export type DashboardTheme = 'standard' | 'milspec';

export const DASHBOARD_THEME_KEY = 'hb-dashboard-theme';
export const MILSPEC_EMBLEM = 'assets/hb/milspec-emblem.webp';
export const MILSPEC_HERO = 'assets/hb/milspec-hero.webp';

/**
 * Dashboard look: "standard" (the default Honey Badger dashboard) or "milspec".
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
      if (this.userChanged || (remote !== 'standard' && remote !== 'milspec')) {
        return;
      }
      if (remote !== this.subject.value) {
        this.subject.next(remote);
      }
      this.apply(remote);
      this.store(remote);
    });
  }

  get theme(): DashboardTheme {
    return this.subject.value;
  }

  get isMilspec(): boolean {
    return this.subject.value === 'milspec';
  }

  static readStored(): DashboardTheme {
    try {
      return localStorage.getItem(DASHBOARD_THEME_KEY) === 'milspec' ? 'milspec' : 'standard';
    } catch (_) {
      return 'standard';
    }
  }

  setTheme(theme: DashboardTheme) {
    if (theme !== 'standard' && theme !== 'milspec') {
      return;
    }
    this.userChanged = true;
    this.subject.next(theme);
    this.apply(theme);
    this.store(theme);

    const payload: any = { dashboardTheme: theme };
    if (this.lastSettings?.colorScheme) {
      payload.colorScheme = this.lastSettings.colorScheme;
    }
    if (this.lastSettings?.primaryColor) {
      payload.primaryColor = this.lastSettings.primaryColor;
    }
    this.themeService.saveThemeSettings(payload).subscribe({
      error: (error) => console.error('Error saving dashboard theme:', error)
    });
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
