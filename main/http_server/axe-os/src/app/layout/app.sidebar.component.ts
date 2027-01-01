import { Component, ElementRef } from '@angular/core';
import { LayoutService } from "./service/app.layout.service";
import { AppMenuComponent } from './app.menu.component';
import { DashboardThemePickerComponent } from '../components/design/dashboard-theme-picker.component';

@Component({
  selector: 'app-sidebar',
  templateUrl: './app.sidebar.component.html',
  imports: [AppMenuComponent, DashboardThemePickerComponent]
})
export class AppSidebarComponent {
    constructor(public layoutService: LayoutService, public el: ElementRef) { }
}

