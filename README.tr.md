# Ultimate Spider-Man — Xbox Yeniden Derleme

[English](README.md) | **Türkçe**

*Ultimate Spider-Man*'in (2005) orijinal Xbox sürümünün Windows ve Android'e resmî olmayan yerel portu. Oyunun x86
kodu önceden C++'a statik olarak yeniden derlenir; Xbox çekirdeği ve XDK kütüphaneleri (Direct3D 8, DirectSound, XAPI)
bilgisayarda yeniden yazılmıştır. Windows'ta Direct3D 12 ve XAudio2, Android'de OpenGL ES ile çalışır.

> [!IMPORTANT]
> **Bu depoda oyun dosyası yoktur.** Yasal yollarla edindiğin kendi oyun kopyan gerekir. Oyundan üretilen kod,
> derlenmiş dosyalar ve oyun verisi asla depoya eklenmemeli ve paylaşılmamalıdır.

> [!NOTE]
> Bu bir hayran projesidir. Marvel, Activision veya Treyarch ile bağlantılı değildir, onlar tarafından
> desteklenmez. Tüm ticari markalar sahiplerine aittir.

## İçindekiler

- [Özellikler](#özellikler)
- [Gerekenler](#gerekenler)
- [Derleme](#derleme)
- [Çalıştırma](#çalıştırma)
- [Ayarlar](#ayarlar)
- [Kontroller](#kontroller)
- [Android](#android)
- [Depo düzeni](#depo-düzeni)
- [Belgeler](#belgeler)
- [Katkıda bulunanlar](#katkıda-bulunanlar)
- [Lisans](#lisans)

## Özellikler

- Emülatör olmadan yerel 64-bit Windows programı.
- İstenen çözünürlük, %50 ile %200 arası çizim ölçeği ve anizotropik filtreleme.
- Arayüzü doğru yerleşen geniş ekran: **Geniş** (can barı ve mini harita köşelerde), **Ortalanmış** (ortada 4:3)
  veya **Gerilmiş** (konsoldaki gibi).
- Klavye ve fare: fareyle kamera, değiştirilebilir tuşlar, oyunun kendi menülerinde fareyle tıklama.
- SDL3 üzerinden Xbox, PlayStation ve Switch Pro kontrolcüleri.
- Ekrandaki düğme simgeleri kullanılan cihaza uyar: Xbox, PlayStation ya da klavye ve fare (atadığın tuşlarla).
- Oyunun kendi görünümünde, İngilizce veya Türkçe oyun içi ayarlar menüsü.
- İsteğe bağlı açılış logo videolarını atlama.
- Oyunun kendi saniyede 30 karesine boşa beklemeden sabitlenir: düşük işlemci kullanımı, telefonlarda az ısınma.
- Dokunmatik kontrollü Android sürümü.

## Gerekenler

**Oyun:** *Ultimate Spider-Man*'in **ABD retail** Xbox diski. `default.xbe` dosyasının SHA-1'i
`b28f66da8784024be2b7d99b3ef8696592ea2861` olmalı; başka sürümler desteklenmez.

**Windows'ta derlemek için:**

| Araç | Sürüm |
|---|---|
| Visual Studio 2022 veya Build Tools | Windows SDK ve geliştirici kabuğu |
| LLVM (Clang ve LLD) | `C:\Program Files\LLVM` içinde |
| CMake | 3.20 veya üstü |
| Ninja | güncel herhangi bir sürüm |
| Python | 3.10 veya üstü (yalnızca yardımcı araçlar için) |

Zydis, toml++, Dear ImGui ve SDL3 ilk yapılandırmada CMake tarafından indirilir.

**Oynamak için:** Windows 10 veya 11 (64-bit), Direct3D 12 destekli ekran kartı ve SSE4.2 destekli işlemci.

## Derleme

1. Retail diskindeki `default.xbe`'yi `assets/retail/default.xbe` olarak kopyala.
2. PowerShell'de derle:

   ```powershell
   .\tools\build-win.ps1
   ```

   İlk derleme XBE'yi `generated/retail/` içine yeniden derler, sonra onu derler; biraz sürer. Bağımlılıkları
   indirmek yerine yerel bir kopyasını kullanmak için `USM_DEPS`'i `zydis-src`, `tomlplusplus-src`, `imgui-src` ve
   `sdl3-src` klasörlerini içeren bir klasöre ayarla.

   Betik olmadan, Visual Studio geliştirici kabuğunda:

   ```powershell
   cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_CXX_COMPILER=clang++
   cmake --build build --target UltimateSpiderManRetail
   ```

3. Program: `build/UltimateSpiderManRetail.exe`.

## Çalıştırma

Oyun için bir klasör aç ve içine şunları koy:

```
UltimateSpiderManRetail.exe
assets/
    default.xbe        retail diskinin default.xbe dosyası
    data/              diskteki data klasörü
```

`UltimateSpiderManRetail.exe`'yi başlat. Yanında şunlar oluşur:

| Yol | İçerik |
|---|---|
| `settings.toml` | Ayarlar (ayarlar menüsünden de değişir) |
| `hdd/` | Xbox sabit diski: kayıtlar `hdd/E/UDATA/41560035/` içinde |
| `logs/` | Günlük dosyaları; sorun olunca en yenisine bak |

## Ayarlar

Ayarlar menüsünü **F1**, kontrolcüde **Back + Start** veya duraklatma menüsündeki **OPTIONS** ile aç.

| Sayfa | Ayarlar |
|---|---|
| Görüntü | Ekran modu (tam ekran, kenarlıksız, pencere), çözünürlük, V-Sync |
| Grafik | Çizim çözünürlüğü, anizotropik filtreleme, geniş ekran düzeni |
| Ses | Ana ses seviyesi, arka plandayken sessiz; oyunun kendi ses, müzik ve titreşim sayfası |
| Kontroller | Klavye ve fare, fare hassasiyeti, eksenleri ters çevirme, tuş atamaları |
| Dil | Oyun dili (diskte varsa İngilizce, Almanca, Fransızca, İspanyolca, İtalyanca), menü dili (İngilizce, Türkçe) |
| Oyun | Açılış videolarını atlama, bütün ayarları sıfırlama |

Menü ilk açılışta İngilizcedir; **Dil** sayfasındaki **Menü dili** ile Türkçeye çevrilir.

## Kontroller

Varsayılan klavye ve fare tuşları (hepsi ayarlar menüsünden değiştirilebilir):

| Eylem | Tuş | Xbox |
|---|---|---|
| Hareket | W A S D | Sol çubuk |
| Kamera | Fare | Sağ çubuk |
| Zıpla / Onayla | Space | A |
| Tutun, yakala / Geri | F | B |
| Yumruk, sallanma hızı | Q | X |
| Tekme, ağda yüksel | E | Y |
| Ağ saldırısı | Farenin sol tuşu | LT |
| Sallan | Farenin sağ tuşu | RT |
| Kamera kilidi | Farenin orta tuşu | Sağ çubuk tıklaması |
| Duraklat | Esc | Start |
| Harita | B | Back |
| Menüde gezinme | Ok tuşları | D-pad |

## Android

APK'yı derlemek, kurmak ve oyununu telefona kopyalamak için [docs/ANDROID.tr.md](docs/ANDROID.tr.md)'ye bak.

## Depo düzeni

| Yol | İçerik |
|---|---|
| `sdk/` | XBE yeniden derleyicisi ve çalışma zamanı (çekirdek, Direct3D 8, ses, giriş) |
| `src/common/`, `src/retail/` | Oyuna özel kod: kancalar, geniş ekran arayüzü, fare, düzeltmeler |
| `config/` | Yeniden derleyici ayarları ve retail XBE'nin fonksiyon adları |
| `gl/` | Android'de kullanılan OpenGL ES çizicisi |
| `android/` | Android uygulaması (Gradle projesi) |
| `tools/` | Derleme betiği, test otomasyonu ve analiz araçları |
| `docs/` | Rehberler |
| `assets/`, `generated/`, `build/` | Oyun dosyaların, üretilen kod ve derleme çıktısı; asla depoya eklenmez |

## Belgeler

- [docs/ANDROID.tr.md](docs/ANDROID.tr.md): Android sürümü.
- [NOTES.md](NOTES.md): portun nasıl çalıştığı ve sorunların nasıl çözüldüğü üzerine teknik notlar (İngilizce).
- [AGENT.md](AGENT.md): otomatik test düzeneği ve oyun içi hata ayıklama araçları (İngilizce).

## Katkıda bulunanlar

- `sdk/` içindeki [XBE Recomp](https://github.com/TGP482) SDK'sı, TGP482 (MIT).
- [SDL3](https://github.com/libsdl-org/SDL), [Dear ImGui](https://github.com/ocornut/imgui),
  [Zydis](https://github.com/zyantific/zydis) ve [toml++](https://github.com/marzer/tomlplusplus).
- *Ultimate Spider-Man*'i Treyarch geliştirdi, Activision yayımladı.

## Lisans

Bu proje [MIT lisansıyla](LICENSE) yayınlanır. `sdk/` içindeki SDK da kendi yazarlarınca MIT lisanslıdır
([sdk/LICENSE](sdk/LICENSE)); üçüncü taraf bildirimleri [sdk/THIRD_PARTY.txt](sdk/THIRD_PARTY.txt) içindedir.

Lisans yalnızca kaynak kodu kapsar. *Ultimate Spider-Man*'in kendisi, kodu veya verisi üzerinde hiçbir hak vermez.
