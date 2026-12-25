import native from 'libosgverse_ohos.so';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { common } from '@kit.AbilityKit';

const TAG: string = 'osgVerseDemo';
const DOMAIN: number = 0x0A11;

@Entry
@Component
struct Index {
  @State info: string = '正在准备资源...';
  @State ready: boolean = false;
  @State selectedDemo: number = -1;
  @StorageProp('osgVerseDemo') @Watch('onDemoParamChanged') demoParam: number = -1;
  private controller: XComponentController = new XComponentController();

  onDemoParamChanged(): void {
    if (this.ready && this.demoParam >= 0 && this.demoParam <= 2) {
      const index: number = this.demoParam;
      AppStorage.setOrCreate('osgVerseDemo', -1);
      this.startDemo(index);
    }
  }

  aboutToAppear(): void {
    // OSG/osgVerse read shaders, models and textures from the real file system.
    // Unpack them from the HAP rawfile into the app sandbox first (no-op after
    // the first launch thanks to a .version marker).
    try {
      const context = getContext(this) as common.UIAbilityContext;
      native.prepareAssets(context.resourceManager, context.filesDir);
      this.ready = true;
      this.info = '请选择示例';
      hilog.info(DOMAIN, TAG, 'prepareAssets done, filesDir=%{public}s', context.filesDir);
    } catch (e) {
      this.info = '资源准备失败: ' + JSON.stringify(e);
      hilog.error(DOMAIN, TAG, 'prepareAssets failed: %{public}s', JSON.stringify(e));
      return;
    }

    // Honour an optional "demo" parameter passed via `aa start --pi demo <index>`.
    const initialDemo = AppStorage.get<number>('osgVerseDemo');
    if (initialDemo !== undefined && initialDemo >= 0 && initialDemo <= 2) {
      AppStorage.setOrCreate('osgVerseDemo', -1);
      this.startDemo(initialDemo);
    }
  }

  startDemo(index: number): void {
    if (!this.ready) return;
    try {
      native.selectDemo(index);
      this.selectedDemo = index;
      hilog.info(DOMAIN, TAG, 'selected demo %{public}d', index);
    } catch (e) {
      this.info = '启动示例失败: ' + JSON.stringify(e);
      hilog.error(DOMAIN, TAG, 'selectDemo failed: %{public}s', JSON.stringify(e));
    }
  }

  @Builder
  DemoButton(index: number, title: string, subtitle: string) {
    Button() {
      Column() {
        Text(title)
          .fontSize(18)
          .fontWeight(FontWeight.Bold)
          .fontColor('#FFFFFFFF')
        Text(subtitle)
          .fontSize(12)
          .fontColor('#FFC8D8E8')
          .margin({ top: 4 })
      }
      .alignItems(HorizontalAlign.Start)
      .width('100%')
    }
    .width('100%')
    .padding({ left: 20, right: 20, top: 14, bottom: 14 })
    .backgroundColor('#FF1B3A5C')
    .borderRadius(12)
    .enabled(this.ready)
    .onClick(() => this.startDemo(index))
  }

  build() {
    Stack({ alignContent: Alignment.Top }) {
      if (this.selectedDemo < 0) {
        // Demo picker, mirroring the three buttons of the Android app.
        Column() {
          Text('osgVerse OHOS')
            .fontSize(26)
            .fontWeight(FontWeight.Bold)
            .fontColor('#FFFFFFFF')
          Text(this.info)
            .fontSize(14)
            .fontColor('#FFB0C4DE')
            .margin({ top: 6, bottom: 28 })

          this.DemoButton(0, 'PBR + Deferred', 'Sponza · 延迟渲染与 IBL 光照')
          this.DemoButton(1, 'Earth + OSGB', 'NASA GIBS 地球与本地倾斜摄影瓦片')
          this.DemoButton(2, 'Gaussian Splatting', '3DGS 鹦鹉 · TEX2D 实例化渲染')

          Text('单指拖动旋转视角')
            .fontSize(12)
            .fontColor('#FF8FA0AE')
            .margin({ top: 28 })
        }
        .width('100%')
        .height('100%')
        .padding({ left: 24, right: 24, top: 64 })
        .backgroundColor('#FF080E18')
      } else {
        // The native surface owned by GraphicsWindowOHOS. Its OHNativeWindow is
        // handed to osgVerse through the NAPI XComponent callbacks.
        XComponent({
          id: 'osgverse_surface',
          type: XComponentType.SURFACE,
          libraryname: 'osgverse_ohos',
          controller: this.controller
        })
          .onLoad((context?: object) => {
            hilog.info(DOMAIN, TAG, 'XComponent onLoad');
            if (context) {
              try {
                native.bindContext(context);
              } catch (e) {
                hilog.warn(DOMAIN, TAG, 'bindContext failed: %{public}s', JSON.stringify(e));
              }
            }
          })
          .width('100%')
          .height('100%')

        // Header / status overlay with a button back to the demo picker.
        Column() {
          Row() {
            Column() {
              Text('osgVerse OHOS')
                .fontSize(20)
                .fontWeight(FontWeight.Bold)
                .fontColor('#FFFFFFFF')
              Text(this.selectedDemo === 0 ? 'PBR + Deferred'
                : (this.selectedDemo === 1 ? 'Earth + OSGB' : 'Gaussian Splatting'))
                .fontSize(12)
                .fontColor('#FFB0C4DE')
                .margin({ top: 2 })
              Text('拖动旋转视角')
                .fontSize(11)
                .fontColor('#FF8FA0AE')
                .margin({ top: 2 })
            }
            .alignItems(HorizontalAlign.Start)
            .layoutWeight(1)

            Button('返回')
              .fontSize(14)
              .padding({ left: 14, right: 14, top: 8, bottom: 8 })
              .backgroundColor('#CC1B3A5C')
              .onClick(() => {
                this.selectedDemo = -1;
              })
          }
          .width('100%')
          .padding({ left: 16, right: 16, top: 12, bottom: 12 })
          .backgroundColor('#99001018')
        }
      }
    }
    .width('100%')
    .height('100%')
    .backgroundColor('#FF000000')
  }
}
