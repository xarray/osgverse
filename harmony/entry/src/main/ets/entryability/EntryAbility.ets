import { AbilityConstant, UIAbility, Want } from '@kit.AbilityKit';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { window } from '@kit.ArkUI';

const TAG: string = 'osgVerseEntry';
const DOMAIN: number = 0x0A11;

export default class EntryAbility extends UIAbility {
  /** Optional integer "demo" parameter (0=PBR, 1=Earth, 2=Gaussian) lets
      `aa start --pi demo <index>` open a specific demo directly. Without it the
      app shows the three-button picker. */
  private storeDemoParameter(want: Want): void {
    const demo = want.parameters?.['demo'];
    if (typeof demo === 'number' && demo >= 0 && demo <= 2) {
      AppStorage.setOrCreate('osgVerseDemo', demo as number);
      hilog.info(DOMAIN, TAG, 'demo parameter = %{public}d', demo as number);
    }
  }

  onCreate(want: Want, launchParam: AbilityConstant.LaunchParam): void {
    hilog.info(DOMAIN, TAG, 'Ability onCreate');
    this.storeDemoParameter(want);
  }

  onNewWant(want: Want, launchParam: AbilityConstant.LaunchParam): void {
    hilog.info(DOMAIN, TAG, 'Ability onNewWant');
    this.storeDemoParameter(want);
  }

  onDestroy(): void {
    hilog.info(DOMAIN, TAG, 'Ability onDestroy');
  }

  onWindowStageCreate(windowStage: window.WindowStage): void {
    hilog.info(DOMAIN, TAG, 'Ability onWindowStageCreate');
    windowStage.loadContent('pages/Index', (err) => {
      if (err.code) {
        hilog.error(DOMAIN, TAG, 'Failed to load content: %{public}s', JSON.stringify(err) ?? '');
        return;
      }
      hilog.info(DOMAIN, TAG, 'Content loaded');
    });
  }

  onWindowStageDestroy(): void {
    hilog.info(DOMAIN, TAG, 'Ability onWindowStageDestroy');
  }

  onForeground(): void {
    hilog.info(DOMAIN, TAG, 'Ability onForeground');
  }

  onBackground(): void {
    hilog.info(DOMAIN, TAG, 'Ability onBackground');
  }
}
