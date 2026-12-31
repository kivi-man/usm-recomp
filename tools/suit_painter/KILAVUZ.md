# Kostüm Boyama kılavuzu

**Açmak:** `usm-recomp` klasöründeki `Kostüm Boyama.bat` dosyasına çift tıkla. İlk açılışta modeller oyunun dosyalarından çıkarılır (Blender gerekir, bir dakika kadar sürer). Program kendi penceresinde açılır, internete bağlanmaz.

## Bir kostüm yapmak
1. **Model seç:** Klasik, Siyah, Güreşçi, Arachno-Man, Peter (kapüşonlu), Peter (ceketli).
2. **Malzeme ve renk seç** (solda). Üst sıra oyunun kendi kostümlerinden, alt sıra yeni malzemeler. Her malzeme her renkte olur; desenlilerde ikinci renk çizgilerin rengidir. Altta desenin sıklığı, açısı, gücü, parlaklığı ve ışıması var.
   - **Oyunun gölgesi** (renklerin altında) her malzemede, her renkte ve vücudun her yerinde çalışır. *Mürekkep*: oyunun mavi kumaşındaki siyah çizgi roman gölgesi. *Yumuşak*: kırmızı kumaştaki gibi, rengi her yerde gösterir. *Olduğu gibi*: orada oyunun gölgesi neyse o kalır.
   - **Mürekkepli kumaş** malzemesi seçili ana rengini alır ve mürekkep gölgeyle boyar.
3. **Boya:**
   - *Fırça / Silgi:* sol tuş. `[` `]` boyu değiştirir. Shift+tık düz çizgi çeker.
   - *Doldur:* vücut bölümü, aynı renkteki alan, oyunun parçası (göz, kırmızı, mavi) ya da bütün model.
   - *Çizgi / Eğri:* basılı tutup çek; eğride sonra fareyle büküp tıkla.
   - *Amblem:* hazırlardan seç ya da `+` ile kendi resmini ekle (saydam zeminli PNG en iyisi). Ctrl+tekerlek boyu, Shift+tekerlek açısı.
   - *Renk al:* her araçta Alt+tık.
4. **Ayna** açıkken sol ve sağ birlikte boyanır (`M`).
5. **Modeli çevir:** sağ tuş döndürür, orta tuş kaydırır, tekerlek yaklaştırır. `1`–`6`: ön, arka, sol, sağ, yüz, göğüs.
6. **Katmanlar** (sağda): her şeyi ayrı katmana boyarsan sonra kolayca değiştirirsin. Göz simgesi gizler, çift tık adını değiştirir.

**Geri al:** Ctrl+Z, yinele Ctrl+Y. **Kaydet:** Ctrl+S. Kaydetmezsen de çalışman dakikada bir ayrı bir kopyaya saklanır; projeyi açarken hangisini istediğini sorar.

## Oyunda giymek
1. **Oyuna gönder**'e bas.
2. Oyunda duraklat, **UNLOCKABLES > COSTUMES** sayfasını aç. Boyadığın kostümler oyunun kendi kostümlerinin ardından, adı ve küçük resmiyle gelir. Seçmek için **A** (klavyede Enter).
3. Oyun, boyadığın modele kendisi geçer; siyah kostümün üstüne boyadıysan siyah kostüm açılmamış olsa da giyilir. Seçimin sonraki açılışta da durur.
4. Boyayı çıkarmak için aynı sayfada oyunun kendi kostümlerinden birini, ya da onlar kilitliyse boyalı kostümlerden hemen önceki **SPIDER-MAN**'i seç.

Modeller arasında **Maskesiz Spider-Man** de var: kostümlü ama maskesiz Peter. Yüzünü ve saçını da boyayabilirsin. Yüzü oyunda kıpırdamaz.

Oyun açıkken gönderdiğin yeni kostüm, sayfa yeniden açılınca görünür. Giydiğin kostümü yeniden gönderirsen üstünde kendiliğinden yenilenir.

Oyunun kendi dosyaları değişmez. Çıkarmak için: `⋯ > Bu kostümü oyundan kaldır`.

## Oyunun gösteremedikleri
- Kumaşın kabartması yoktur; desenler düz çizilir.
- Parlaklık sert kenarlı bir ışık lekesidir, çevreyi yansıtmaz. Işıma gölgelenmeyen renktir, çevresini aydınlatmaz.
- Hasar delikleri boyanmış klasik kostümde de açılır, ama kenardan sarkan kumaş parçaları çizilmez.

Projeler `extracted/suit_painter/projects` içindedir; silinenler `deleted` klasörüne taşınır. Kostüm dosyaları ve modeller oyunun içeriğini taşır: **paylaşma, internete yükleme.**
