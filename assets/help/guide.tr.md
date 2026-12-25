# LoomPixel ile dokuma

Bu kılavuz dokuma ve halı işlevlerini kısaca anlatır. Komutlar `Menü > Komut` biçiminde yazılıdır. LoomPixel yalnızca açık biçimler yazar; hiçbir tezgâh üreticisinin dosyasını üretmez. İlk dokumadan önce küçük bir numuneyle deneyin.

`Yardım > Örnek: Taraklı Halı` ve `Yardım > Örnek: Çift Katlı Kumaş` denemeniz için hazır birer desen açar. Sıklıkları, örgüleri ve iplikleri örnektir, bir işletmeden alınmamıştır.

## 1. Desenden kumaşa

1. `Renkler > Renkleri Azalt…` ile desenin renklerini ipliklerinkine indirin. Taramalar için **Belirgin biçimde farklı renkler** yöntemi uygundur: gürültülü bir zemin tek renk kalır, küçük bir motifin rengi kaybolmaz. Tarayıcı dosyaya Adobe RGB gibi bir renk profili yazdıysa renkler dosya açılırken dönüştürülür.
2. `Tekstil > Jakar Verileri` panelinde sıklıkları, çözgü ve atkı renklerini girin.
3. `Tekstil > Renklere Örgü Ata` ile her renge bir örgü verin. Kendi örgünüzü `Tekstil > Örgü Düzenleyici` içinde çizebilir veya **Üret…** düğmesiyle “3/1 1/3, adım 1” gibi bir yazımdan yapabilirsiniz.
4. `Tekstil > Deseni Dokuma için Denetle` hataları yerleriyle listeler; bir bulguya tıklayınca yeri gösterilir.
5. `Tekstil > Kumaş ve Armür Planı Önizlemesi` kumaşın ön ve arka yüzünü, armür planını ve kesiti gösterir. Orada tek bir işareti elle de değiştirebilirsiniz.

## 2. Çok katlı kumaş

**Jakar** panelinin **Kumaş** sayfasında çözgü ve atkı sistemi eklenir. Sıra, tellerin hangi sisteme ait olduğunu söyler: `1 1 2`, birinci sistemden iki tel, ikinciden bir tel demektir.

**Örgüler** sayfasında birleşik örgü kurulur: her çözgü ve atkı sistemi çifti için biri üstte mi, altta mı, yoksa birlikte mi dokunuyor seçilir. Çift katlı kumaş için hazır bir düğme vardır. Hazır bir örgü, sistemlerine de ayrılabilir.

## 3. İplik renklerini desenden almak

`Tekstil > İplik Renklerini Desenden Al…` her desen rengini hangi ipliğin göstereceğini sorar. Her atkı, satırının gerektirdiği ipliği alır. `Tekstil > İplik Renklerini Kenarlarda Göster` sonucu tuvalin kenarında gösterir. Bir satır, sistemindeki tel sayısından çok iplik gerektiriyorsa denetim yerini bildirir.

## 4. Harnış planı

`Tekstil > Harnış Planı…` kumaşın soldan sağa bölümlerini listeler: düz, sivri, elle girilen ve kumaş kenarı. Elle girilen sıra `1-400 399-2 5x3 0` gibi yazılır; 0, platini olmayan teldir. Boş ve özel görevli platinler ayrı sayfadadır. Bir tel veya platin numarası yazarak iki yönde arayabilirsiniz. Planlar adla kütüphaneye kaydedilir.

## 5. Uzun atlamalar

`Tekstil > Uzun Atlamaları Düzelt…` ön ve arka yüzün sınırlarını ayrı ayrı alır, eklenecek bağlama noktalarını gösterir ve düzeltemediklerini söyler. Korunacak renkleri işaretleyebilir, yalnızca seçimin içinde çalışabilir veya atlamaları tek tek seçebilirsiniz. Hepsi tek adımda geri alınır.

## 6. Dışa ve içe aktarma

`Tekstil > Dokuma için Dışa Aktar…` armür planını PNG, BMP, CSV, metin veya WIF olarak yazar. **Sütunlar** ayarı desenin tellerini, harnışın platinlerini ya da kumaşın bütün tellerini seçer. `Tekstil > WIF İçe Aktar…` başka programların örgü taslaklarını örgü veya yeni desen olarak açar.

## 7. Taraklı havlı halı

`Tekstil > Taraklı Havlı Halı…`

1. Desen bir taramadan geliyorsa önce **Benzer İplikleri Birleştir** düğmesine basın. **Tarakları Desenden Al…** düğmesi, istediğiniz tarak sayısına ve en dar şeride göre her tarağın iplik sırasını hazırlar.
2. Pembe ilmeler, o yerde hiçbir tarakta doğru ipliğin bulunmadığını gösterir. Bir bulguya tıklayınca yeri açılır.
3. **Renkler** sayfasında bir rengin ipliği, tarağı, kesik veya bukle oluşu ve hav yüksekliği değiştirilir.
4. Yüz yüze dokumada alt halı aynalıdır ve bütün hav kesilir.

`Tekstil > Tarak ve Cağlık Listesini Dışa Aktar…` her ilmenin tarağını resim, ipliklerin sırasını tablo olarak yazar. Zemin örgüsü ve hav çözgülerinin kalkışı hesaplanmaz; bunlar makineye göre değişir.

## 8. İplikler

`Tekstil > İplik Kütüphanesi ve Tarama…` iplikleri numara, büküm, çap ve malzemeyle saklar. **Taramadan…** ile düz kâğıtta taranmış bir ipliğin resmini açın ve bir parçasını dikdörtgen içine alın: program ipliği düzleştirir, dikişsiz doku yapar, ortalama rengini ve çözünürlük biliniyorsa çapını bulur. Aynı pencerede desenin tellerine iplik atanır.

## 9. Simülasyon

`Tekstil > Halı veya Kumaş Simülasyonu…` penceresinde **Dokunduğu gibi** seçenekleri armür planını, bütün iplik sistemlerini ve iplikleri ya da halının taraklarını kullanır. Simülasyon göze yöneliktir; çekme veya aşınma hesabı yapmaz.

## 10. İplik tüketimi

`Üretim > İplik ve Üretim Verileri` panelinde hav yüksekliği, tabandaki iplik, numaralar ve fiyatlar girilir. Halının tarakları varsa ilme sayısı ve ölü iplik onlardan hesaplanır; bunun için taraklı halı penceresinde ölü ipliğin kıvrımı girilmelidir. Eksik bir değer uydurulmaz, ne gerektiği yazılır.

## 11. Çizerken işe yarayanlar

- **Renkler** panelindeki **Koru** düğmesi, seçili rengi çizimden korur. Birden çok renk korunabilir.
- `Desen > Renk Geçişiyle Doldur…` yalnızca verdiğiniz renklerle, karışık piksellerle geçiş yapar.
- `Görüntü > Bordürü Koruyarak Boyutlandır…` halının başka boylarını türetir: bordür ve köşeler aynı kalır, orta kısım rapor rapor büyür.
- `Görüntü > Deseni Yeniden Boyutlandır…` içindeki **Yumuşak kenarlar, renkleri korur** yöntemi yeni renk üretmeden büyütür.
- `Dönüşüm > Kaleydoskop…` seçimin bir dilimini ortanın çevresinde aynalar.

## Yeni sürümler

LoomPixel günde bir kez, açılırken yeni sürüm olup olmadığına bakar. `Yardım > Güncellemeleri Denetle…` ile istediğiniz zaman da bakabilirsiniz. Siz onaylayınca yeni sürümü indirir, program kapanınca kurar ve yeniden açar. Günlük aramayı `Düzen > Tercihler…` içinde kapatabilirsiniz.

## Bir sorun olursa

`Yardım > Günlükleri Tek Dosyaya Kaydet…` şimdiki, önceki ve en son çöken oturumun günlüklerini tek bir metin dosyasında toplar. Dosyada açtığınız dosyaların adları geçebilir; desenlerin kendisi içinde yoktur.
