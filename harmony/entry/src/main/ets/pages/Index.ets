import native from 'libosgverse_ohos.so';
import { hilog } from '@kit.PerformanceAnalysisKit';

const TAG: string = 'osgVerseDemo';
const DOMAIN: number = 0x0A11;

interface DemoItem {
  id: number;
  title: string;
  subtitle: string;
}

@Entry
@Component
struct Index {
  @State demos: DemoItem[] = [
    { id: 0, title: '旋转立方体', subtitle: 'Spinning Cube · GLES3' },
    { id: 1, title: '旋转球体', subtitle: 'Sphere · Trackball' },
    { id: 2, title: '星空点云', subtitle: 'Star field · Points' },
  ];
  @State selected: number = 0;
  @State menuVisible: boolean = true;
  @State info: string = '初始化中...';
  private controller: XComponentController = new XComponentController();

  private select(index: number): void {
    this.selected = index;
    try {
      native.selectDemo(index);
      this.info = this.demos[index].title + ' · ' + this.demos[index].subtitle;
    } catch (e) {
      this.info = '切换失败: ' + JSON.stringify(e);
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

      // Header
      Column() {
        Row() {
          Column() {
            Text('osgVerse OHOS')
              .fontSize(20)
              .fontWeight(FontWeight.Bold)
              .fontColor('#FFFFFFFF')
            Text(this.info)
              .fontSize(12)
              .fontColor('#FFB0C4DE')
              .margin({ top: 2 })
          }
          .alignItems(HorizontalAlign.Start)
          .layoutWeight(1)

          Button(this.menuVisible ? '隐藏' : '例子')
            .fontSize(14)
            .padding({ left: 14, right: 14, top: 6, bottom: 6 })
            .backgroundColor('#33000000')
            .onClick(() => { this.menuVisible = !this.menuVisible; })
        }
        .width('100%')
        .padding({ left: 16, right: 16, top: 12, bottom: 12 })
        .backgroundColor('#99001018')
      }

      // Demo selector: choose which example runs on the surface
      if (this.menuVisible) {
        Column() {
          Text('选择例子').fontSize(16).fontColor('#FFFFFFFF')
            .margin({ bottom: 10 })

          ForEach(this.demos, (item: DemoItem, index: number) => {
            Row() {
              Column() {
                Text(item.title).fontSize(16).fontColor('#FFFFFFFF')
                Text(item.subtitle).fontSize(11).fontColor('#FF90A0B0')
                  .margin({ top: 2 })
              }
              .alignItems(HorizontalAlign.Start)
              .layoutWeight(1)

              if (index === this.selected) {
                Text('运行中').fontSize(12).fontColor('#FF66EE88')
              }
            }
            .width('100%')
            .padding({ left: 14, right: 14, top: 12, bottom: 12 })
            .margin({ bottom: 8 })
            .borderRadius(10)
            .backgroundColor(index === this.selected ? '#CC1B4A6B' : '#991A1F26')
            .onClick(() => { this.select(index); })
          })

          Text('拖动可旋转视角 · 点击「隐藏」查看全屏')
            .fontSize(11)
            .fontColor('#FF8FA0AE')
            .margin({ top: 6 })
        }
        .width('calc(100% - 32vp)')
        .padding(16)
        .margin({ top: 76 })
        .borderRadius(14)
        .backgroundColor('#B3000B12')
      }
    }
    .width('100%')
    .height('100%')
    .backgroundColor('#FF000000')
  }
}
