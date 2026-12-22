import native from 'libosgverse_ohos.so';
import { hilog } from '@kit.PerformanceAnalysisKit';
import { common } from '@kit.AbilityKit';

const TAG: string = 'osgVerseDemo';
const DOMAIN: number = 0x0A11;

@Entry
@Component
struct Index {
  @State info: string = '正在准备 PBR 资源...';
  private controller: XComponentController = new XComponentController();

  aboutToAppear(): void {
    // OSG/osgVerse read shaders, the Sponza model and the skybox from the real
    // file system. Unpack them from the HAP rawfile into the app sandbox first
    // (no-op after the first launch thanks to a .version marker).
    try {
      const context = getContext(this) as common.UIAbilityContext;
      native.prepareAssets(context.resourceManager, context.filesDir);
      this.info = 'PBR 渲染 · Sponza (IBL 光照)';
      hilog.info(DOMAIN, TAG, 'prepareAssets done, filesDir=%{public}s', context.filesDir);
    } catch (e) {
      this.info = '资源准备失败: ' + JSON.stringify(e);
      hilog.error(DOMAIN, TAG, 'prepareAssets failed: %{public}s', JSON.stringify(e));
    }
  }

  build() {
    Stack({ alignContent: Alignment.Top }) {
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

      // Header / status overlay
      Column() {
        Row() {
          Column() {
            Text('osgVerse OHOS · PBR')
              .fontSize(20)
              .fontWeight(FontWeight.Bold)
              .fontColor('#FFFFFFFF')
            Text(this.info)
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
        }
        .width('100%')
        .padding({ left: 16, right: 16, top: 12, bottom: 12 })
        .backgroundColor('#99001018')
      }
    }
    .width('100%')
    .height('100%')
    .backgroundColor('#FF000000')
  }
}
