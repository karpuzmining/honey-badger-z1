import { DashboardThemePickerComponent } from './dashboard-theme-picker.component';
import { Component } from '@angular/core';
import { ThemeConfigComponent } from './theme-config.component';

@Component({
    selector: 'app-design',
    templateUrl: './design.component.html',
    imports: [ThemeConfigComponent, DashboardThemePickerComponent]
})
export class DesignComponent {
  constructor() { }
}
