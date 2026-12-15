# watsup

ungoogled-chromium'u `--app=https://web.whatsapp.com` modunda çalıştıran hafif Win32 tray sarmalayıcısı.

## Özellikler
- **Ayrı profil:** `%LOCALAPPDATA%\watsup\profile` altında kalıcı oturum.
- **Arka planda canlı:** Uyku ve throttling bayrakları kapalı; küçültüldüğünde tray'e gizlenir, X ile kapatılırsa gizli olarak yeniden başlatılır.
- **Odak çalmaz:** Kullanıcı istemedikçe pencereyi öne getirmez.
- **Okunmamış rozeti:** `--remote-debugging-pipe` (CDP) üzerinden sayfa içi `Runtime.addBinding` ile okunmamış sayısını alır ve tray ikonuna rozet basar (CDP kapalıysa pencere başlığından okur).
- **Sağ tık menüsü:** Göster / Gizle, Sayfayı Yenile, DevTools Aç, Windows ile Başlat, Çıkış.

## Derleme
```bat
build.bat           :: Varsayılan x64 derleme -> bin\watsup.exe
build.bat x86       :: 32-bit x86 derleme -> bin\x86\watsup.exe
build.bat release   :: x86 + x64 exe ve zip paketleri -> dist\
```

## İsteğe bağlı ayarlar (`watsup.ini`)
`watsup.exe` ile aynı klasörde `watsup.ini` oluşturulabilir:
```ini
[watsup]
chrome=C:\Users\Deniz\AppData\Local\Chromium\Application\chrome.exe
profile=C:\Users\Deniz\AppData\Local\watsup\profile
cdp=1
```

## Log dosyası
`%LOCALAPPDATA%\watsup\watsup.log`
