import { Component } from '@angular/core';
import { AsyncPipe } from '@angular/common';
import { DashboardTheme, DashboardThemeService } from '../../services/dashboard-theme.service';

@Component({
  selector: 'app-dashboard-theme-picker',
  imports: [AsyncPipe],
  template: `
    <div class="hb-theme-picker" role="group" aria-label="Dashboard theme">
      <div class="hb-theme-picker-label">Theme:</div>
      <div class="hb-theme-picker-options">
        <button type="button" (click)="select('standard')" [attr.aria-pressed]="(theme$ | async) === 'standard'">Standard</button>
        <button type="button" (click)="select('milspec')" [attr.aria-pressed]="(theme$ | async) === 'milspec'">Mil-Spec</button>
        <button type="button" (click)="select('classic')" [attr.aria-pressed]="(theme$ | async) === 'classic'">Classic</button>
      </div>
    </div>
  `
})
export class DashboardThemePickerComponent {
  readonly theme$;

  constructor(private dashboardTheme: DashboardThemeService) {
    this.theme$ = this.dashboardTheme.theme$;
  }

  select(theme: DashboardTheme) {
    this.dashboardTheme.setTheme(theme);
  }
}
