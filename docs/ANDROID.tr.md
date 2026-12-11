# Ultimate Spider-Man (Xbox) Android'de

[English](ANDROID.md) | **Türkçe**

Bu rehber, kendi retail `default.xbe`'nden Android sürümünü derlemeyi, telefona kurmayı ve oyunu çalıştırmayı anlatır.

> [!IMPORTANT]
> APK, senin oyun kopyandan üretilmiş kod içerir. **Başkalarıyla paylaşma, internete yükleme.** Oyun dosyaları da
> APK'nın içinde değildir; kendi kopyanı telefona ayrıca koyarsın.

> [!NOTE]
> Deneysel sürüm. Windows sürümündeki düzeltmelerin hepsi içinde (push-buffer yorumlayıcı, paletler, bellek,
> gölgeler). Snapdragon 8 Elite'li (Adreno 830) bir telefonda denendi: şehirde 30 fps.

## Gerekenler

| | |
|---|---|
| **Telefon** | Android 8.0 veya üstü, 64-bit (ARM64), OpenGL ES 3.1+ (3.2 önerilir), en az 4 GB RAM |
| **Depolama** | Çıkarılmış oyun dosyaları için ~1,3 GB, ayrıca ~200 MB |
| **Oyun** | Kendi *Ultimate Spider-Man* **ABD retail Xbox** diskin: `default.xbe` SHA-1 `b28f66da8784024be2b7d99b3ef8696592ea2861` |
| **APK** | [APK'yı derlemek](#apkyı-derlemek) bölümündeki gibi derlenir |

## 1. APK'yı kur

Telefonu USB ile bağla, **Dosya aktarımı** (MTP) modunu seç, APK'yı **Download** klasörüne kopyala, telefonda
Dosyalar uygulamasından açıp kur ("Bilinmeyen uygulamalar" iznini ver). USB hata ayıklama açıksa:

```bash
adb install -r UltimateSpiderMan-Android.apk
```

## 2. Uygulamayı bir kez aç

**Ultimate Spider-Man** simgesine dokun. İlk açılışta *Game not found* der ve kendi klasörünü oluşturur. Tamam'a dokun.

## 3. Oyunu kopyala

Hedef klasör: `Telefon depolama alanı / Android / data / com.usm.xbox / files / game /`

Bilgisayardan USB (MTP) ile şunlardan birini kopyala:

- **Çıkarılmış dosyalar (önerilen, küçük):** `default.xbe` ve yanında `data` klasörü.
- **Disk imajı:** `.iso` dosyasının kendisi. Redump imajı 7,8 GB'tır (video bölümü dahil); telefonda yer varsa olur.

> **`adb push` kullanma:** oraya `adb` ile kopyalanan dosyayı uygulama okuyamaz. USB dosya aktarımı (MTP) ile kopyala.

## 4. Oyna

Uygulamayı yeniden aç: açılış videoları, başlık ekranı, **PRESS START**. İlk dakikalardaki kısa takılmalar shader
derlemesindendir; `cache/shaders.cache`'e yazılır ve sonraki açılışlarda geçer.

## Kontroller

| Ekrandaki yer | Xbox tuşu |
|---|---|
| Sol altta çubuk (başparmağın değdiği yerden başlar) | Sol analog (hareket) |
| Sağ yarıda boş yere sürükleme | Sağ analog (kamera) |
| **A / B / X / Y** | A / B / X / Y |
| **LT / RT**, **BLK / WHT** | Tetikler, Black / White |
| **START / BACK** (üst orta), telefonun geri tuşu | Start / Back; geri tuşu Start'tır |

Bluetooth/USB Xbox, PlayStation ve Switch Pro kontrolcüleri çalışır; kontrolcüye basınca ekrandaki tuşlar gizlenir.

Duraklatma menüsündeki **OPTIONS**, oyunun kendi seçenekler sayfasını açar (PC'deki ayarlar menüsü telefonda yok).
Oyunun menüleri dokunmatik tuşlarla gezilir; menüye dokunarak seçim henüz yok.

`files/controls.ini` (ilk açılışta oluşur): `camera_sensitivity` (kamera hızı, 1.0), `invert_y`, `size`, `opacity`.

## Dosyalar (`Android/data/com.usm.xbox/files/`)

| Klasör | İçerik |
|---|---|
| `game/` | Oyun kopyan |
| `save/progress/` | Kayıtlar. **Uygulamayı kaldırmadan önce yedekle**: Android uygulamayla birlikte siler. |
| `save/data/`, `cache/` | Xbox sabit diskinin geri kalanı, shader listesi (`cache` silinebilir) |
| `logs/` | `usm_NNN.log`: sorun olunca en yenisine bak |

Windows'taki kaydını taşımak için: Windows exe'sinin yanındaki `hdd\E\UDATA\41560035\` içindeki klasörü telefonda
`save/progress/` altına kopyala.

## APK'yı derlemek

1. Windows sürümünü bir kez derle ([README](../README.tr.md#derleme)): `generated/retail` oradan gelir.
2. Android SDK, NDK 28.2.13676358, JDK 17 veya 21; `android/local.properties` içinde `sdk.dir=…`.
3. `android` klasöründe: `gradlew.bat assembleDebug -PABIS=arm64-v8a` (emülatör için `,x86_64` ekle).
4. Çıktı: `android/app/build/outputs/apk/debug/app-debug.apk`.

`android/CMakeLists.txt`, Windows derlemesi gibi `generated/retail/named_sources.txt` içindeki isimli dosyaları
(`generated/retail/src/`) da ekler. PC tarafına yeni bir fonksiyon eklenirse (`core/input.h`, `app/app.h`), Android
karşılığı `android/src/input.cpp` / `android/src/app.cpp` içine de konmalı, yoksa bağlama hatası verir.

SDL3 kaynağı, varsa Windows derlemesinin `build/_deps/sdl3-src` klasöründen alınır; yoksa CMake indirir.

## Geliştirici notları

### Geniş ekran ve gölgeler

- Arayüzü PC'deki gibi `src/retail/wide_ui.cpp` yerleştirir (Geniş düzen). GL çizicisinin 2B'yi 4:3'e daraltan
  `Squeeze` adımı telefonda yalnızca filmler için çalışır (`Picture.flat_placed`, `android/src/backend.cpp`); yoksa
  arayüz iki kez daraltılırdı.

### Isınma

İki iş parçacığı boşken de bir çekirdeği sürekli %100 çalıştırıyordu:

- Oyunun kare sınırlayıcısı (`app::tick`, 0x0017D3C0) karenin süresi dolana kadar GetTickCount'u döngüde okur.
  Konsolda sorun değildi; burada karelerin arasında bir çekirdek boşa döner. `src/retail/frame_wait.cpp` bu
  döngüdeki okumalarda yarım milisaniye uyutur. Oyunun iş parçacığı %100'den ~%48'e (PC'de %99'dan %18'e) indi,
  kare hızı aynı (29,4 fps).
- `android/src/main.cpp` olay döngüsü: `SDL_WaitEventTimeout` Android'de hiç uyumuyordu (olay yokken de %100).
  Artık olaylar `SDL_PollEvent` ile alınır, olay yoksa 4 ms beklenir: %100'den ~%4'e.
- Kareler saniyede 30'a sabitlenir (`app::Pace`, `android/src/app.cpp`): oyunun mantığı zaten 30 karede çalışır,
  fazlası boşa çizimdir. Çizim iş parçacığı ~%44'ten ~%30'a indi.

Ölçmek için: `adb shell top -H -p $(adb shell pidof com.usm.xbox)`.
