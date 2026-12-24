# Pliki własnościowe do Lumii 950 (talkman) – jak je zdobyć

Ten poradnik jest dla Ciebie, jeśli chcesz zbudować LineageOS dla Lumii 950 samodzielnie.
Do budowy potrzeba około 550 plików, których **nie wolno nam publikować**. Zbierasz je
ze źródeł, które sam sobie zdobywasz. Jeden skrypt kładzie je we właściwym miejscu i je sprawdza.

Wersja angielska: [EXTRACT.md](EXTRACT.md). Tabela pochodzenia plików (po angielsku): [../extract/sources.md](../extract/sources.md).

Wystarczą cztery kroki. Zaplanuj około godziny, głównie na pobieranie.

---

## Czego potrzebujesz

Komputer z Linuksem (albo Windows z WSL). Około 10 GB wolnego miejsca na dysku.

| Rzecz | Co to jest | Skąd |
|---|---|---|
| Python 3.8 lub nowszy | uruchamia skrypt | menedżer pakietów (`python3`) |
| 7-Zip (`7z`) | otwiera obrazy dysków | pakiet `p7zip` / `7zip` (https://www.7-zip.org) |
| git | pobiera pliki Clark | pakiet `git` |
| **Źródło A: obraz fabryczny Nexusa 5X** | pliki Qualcomma (modem, GPS, grafika, ...) | https://developers.google.com/android/images (Nexus 5X, `8.1.0 (OPM3, Jan 2018)`) |
| **Źródło B: pliki Moto X Style („clark”)** | biblioteki aparatu, menedżer termiczny | GitHub `TheMuppets/proprietary_vendor_motorola` |
| **Źródło C: Twoja własna Lumia 950** | firmware modemu, dźwięku, aparatu i dotyku, czcionki i dźwięki Windows, firmware NFC | Twój telefon, model RM-1104 |
| Źródło D (małe): repozytorium vendor społeczności | 14 dodatkowych plików | GitHub `Android4Lumia950/android_vendor_msft_talkman` |
| Pakiet Pythona `unicorn` | liczy dwie tabele kolorów i trzy nagłówki aparatu | `python3 -m pip install --target extract/.pylib unicorn` (raz, krok 1.5) |

Możesz zacząć od jednego źródła. Skrypt powie, czego jeszcze brakuje.

---

## Krok 1. Zdobądź każde źródło

### 1.1 Obraz fabryczny Nexusa 5X (źródło A)

1. Otwórz https://developers.google.com/android/images
2. Znajdź **Nexus 5X (bullhead)**, wersja **8.1.0 (OPM3.171019.014, Jan 2018)**.
3. Przeczytaj licencję na tej stronie. Kliknij **Link** i zapisz plik zip (około 1 GB).
   Plik nazywa się `bullhead-opm3.171019.014-factory-79f53247.zip`.
4. Sprawdź, czy plik jest poprawny. Uruchom:

```
sha256sum bullhead-opm3.171019.014-factory-79f53247.zip
```

Wynik musi zaczynać się od `79f532473db66f4a494229198d967601e104a4a2f7acbfa246ce512c43926f29`.
**Nie** rozpakowuj tego zipa. Skrypt czyta go w takiej postaci, jaka jest.

### 1.2 Pliki Clark (źródło B)

Poniższe polecenia pobierają tylko folder `clark` w jednej, dokładnej wersji.

```
git clone --filter=blob:none --no-checkout https://github.com/TheMuppets/proprietary_vendor_motorola.git
```

```
cd proprietary_vendor_motorola
git checkout e7d7ee73da86b24f2cf626fc7438491bb7dc15b2 -- clark
cd ..
```

(To gałąź `lineage-17.1`. Dokładny commit ma znaczenie: inne wersje mają inne sumy kontrolne.)

### 1.3 Pliki z Twojej Lumii 950 (źródło C)

Potrzebujesz kopii plików Windows 10 Mobile z **Twojego własnego telefonu**. Model musi to być
**RM-1104** (jedna karta SIM). Inne modele mają inne pliki i skrypt ich nie przyjmie.

**Niczego nie zmieniaj w telefonie.** Tylko z niego czytasz.

**Sposób 1: tryb pamięci masowej (tak zrobili autorzy).**

1. Na komputerze z Windows zainstaluj **WPinternals** (https://github.com/ReneLergner/WPinternals).
2. Podłącz telefon kablem USB. Uruchom WPinternals.
3. Postępuj według narzędzia: potrafi odblokować bootloader i przełączyć telefon w
   **Mass Storage Mode** (tryb pamięci masowej).
   (Odblokowanie zmienia telefon. Zrób to tylko, jeśli to akceptujesz. Najpierw zrób kopię zapasową.)
4. Komputer pokaże kilka nowych dysków. Duży nazywa się **MainOS**
   (albo **Windows**, jeśli telefon już uruchamia Windows na ARM).
5. Wybierz, jak przekazać pliki skryptowi:
   * **Na Linuksie** podłącz telefon i zamontuj dużą partycję tylko do odczytu. Najpierw ją znajdź:

```
lsblk -o NAME,SIZE,PARTLABEL
```

```
sudo mkdir -p /mnt/mainos
sudo mount -o ro /dev/sdX37 /mnt/mainos
```

   Zamień `sdX37` na partycję z etykietą `MainOS` (w RM-1104 miała numer 37).
   Potem w kroku 2 użyj `--lumia /mnt/mainos`. Telefon ma jeszcze jedną partycję, **PROGRAMS**.
   Są na niej aplikacje Aparat i Ustawienia z Windows. Zamontuj ją tak samo (`/mnt/programs`)
   i podaj jako drugie `--lumia /mnt/programs`.
   * **Na Windows** skopiuj pliki z listy w [../extract/sources.md](../extract/sources.md)
     (tabela „Lumia 950 files”) z `Windows\System32`, `Windows\System32\Drivers`, `Windows\Fonts`
     i `Windows\Media` oraz dwa pakiety z `PROGRAMS\CommonFiles\Xaps` do jednego nowego
     folderu, np. `lumia-files`. Przenieś ten folder na komputer z Linuksem.
     Podfoldery nie mają znaczenia. Liczą się tylko nazwy plików.

**Telefon nie ma już Windows?** Pobierz oryginalne oprogramowanie narzędziem Microsoftu
**Windows Device Recovery Tool** (zapisuje plik `.ffu`), przywróć nim telefon, a potem użyj sposobu 1.
Samego pliku `.ffu` nasz skrypt nie czyta.

**Plik modemu.** Firmware modemu i MBA jest w pliku `modem.img` (70 MiB) z instalatora Androida
dla Lumii 950 od społeczności (folder `installer\DATA\`; patrz [INSTALL.md](INSTALL.md)).
Zachowaj ten plik. Podajesz go skryptowi jako drugi `--lumia`.

**Skrót bez zrzutu telefonu (tylko dla części firmware z Windows).** Publiczne repozytorium
`firmware-microsoft-talkman` zawiera te same pliki dźwięku, DSP i dotyku. Sklonuj je i podaj przez `--fwrepo`:

```
git clone https://github.com/Android4Lumia950/firmware-microsoft-talkman.git
```

(Plików aparatu `.dcc` i modemu w nim nie ma. Do nich nadal potrzebujesz telefonu.)

### 1.4 Repozytorium vendor społeczności (źródło D)

```
git clone --branch lineage-18.1-julian https://github.com/Android4Lumia950/android_vendor_msft_talkman.git
```

### 1.5 Dwa małe dodatki

* **Firmware Wi-Fi:** nic nie trzeba robić. Jedyny potrzebny publiczny plik
  (`linux-firmware`, `ath10k/QCA6174/hw3.0/firmware-6.bin`) jest już w tym repozytorium
  (`wifi/firmware-reference/`), a skrypt sam go używa.
* **Pakiet Pythona `unicorn`:** dwie tabele kolorów aparatu (`windows-*-color.lcm`) są liczone
  na Twoim komputerze z plików Twojego telefonu, podobnie cztery nagłówki kodu aparatu (`talkman_cpp_n1_data.h`,
  `talkman_cpp_n1_knots_data.h`, `talkman_isp_demosaic_data.h`, `talkman_yboost_curve.h`), bez których ROM się nie zbuduje. (`talkman_asf_ds_data.h` jest opcjonalny: bez niego
  `re16.asfds` nic nie robi.) Do tego
  potrzebny jest `unicorn` (emulator procesora).
  Zainstaluj go raz:

```
python3 -m pip install --target extract/.pylib unicorn
```

(Bez niego wszystko inne działa. Skrypt powie, że brakuje tylko tych dwóch tabel.)

---

## Krok 2. Uruchom jedno polecenie

Wejdź do folderu urządzenia i uruchom skrypt. Każde źródło jest opcjonalne. Użyj tych, które masz.

```
cd device/msft/talkman
```

```
./extract/extract-all.sh \
    --bullhead  ~/Downloads/bullhead-opm3.171019.014-factory-79f53247.zip \
    --clark     ~/proprietary_vendor_motorola \
    --lumia     /mnt/mainos \
    --lumia     /mnt/programs \
    --lumia     ~/installer/DATA/modem.img \
    --community ~/android_vendor_msft_talkman
```

Skrypt:

* kopiuje każdy plik do `vendor/msft/talkman/proprietary/` (tam szuka budowa),
* sprawdza każdy plik według `extract/sha256-manifest.txt`,
* instaluje tylko pliki z poprawną sumą,
* kopiuje nasze własne makefile (`extract/vendor-tree/`, bez blobów) do `vendor/msft/talkman/`, więc
  całe drzewo `vendor/msft/talkman` można odtworzyć z tego repozytorium i Twoich źródeł,
* z pliku Nexusa 5X buduje załatany plugin Widevine (`drm/prebuilt/vendor/lib*/mediadrm/libwvdrmengine.so`),
  gdy podasz `--bullhead`,
* wycina `windows-factory-{rear,front}.bin` z plików `.dcc` aparatu Twojego telefonu oraz, jeśli wśród
  źródeł `--lumia` jest partycja `PROGRAMS` (`CommonFiles\Xaps\displaysettings.appx`), cztery obrazy
  profilu kolorów do `extract/out/` (używa ich `patches/apply.sh`),
* kopiuje czcionki Segoe, dźwięki aparatu i dwie ikony, które pokazuje aplikacja aparatu (z `Windows\Fonts`,
  `Windows\Media` i pakietu Aparat z `PROGRAMS`) do `vendor/msft/talkman/proprietary/vendor/etc/lumiacamera/`;
  ROM instaluje je jako `/vendor/etc/lumiacamera/`,
* tworzy plik kalibracji ekranu `vendor/etc/lumia_colour_prior.bin` z
  `Windows\System32\Drivers\ColorData.bin` (dla opcjonalnych kolorów jak w Windows),
* liczy dwie tabele kolorów aparatu `camera/windows_color/windows-{rear,front}-color.lcm`
  (około dwóch minut; potrzebny `unicorn`, krok 1.5),
* zapisuje źródło firmware układu NFC `nfc/src/libpn547_fw.c` z `Windows\System32\nxppn547fw.dat`,
  cztery małe tabele aparatu (nagłówki C) ze sterowników aparatu i pliku strojenia Twojego telefonu,
  a `wifi/WCNSS_cfg.dat` bierze z obrazu Nexusa 5X. Te wygenerowane pliki trafiają do drzewa urządzenia
  i są ignorowane przez git (lista: blok „Generated by extract-all.sh” w `.gitignore`),
* można go uruchamiać ponownie w dowolnej chwili. Pliki, które są już dobre, są pomijane.

Dla obrazu Nexusa potrzebuje około 4 GB miejsca tymczasowego (w `extract/.work`, na końcu jest usuwane).
Żeby tylko sprawdzić to, co już masz, dodaj `--verify-only`:

```
./extract/extract-all.sh --verify-only
```

---

## Krok 3. Przeczytaj wynik

Na końcu zobaczysz tabelę. Każdy wiersz to jedna grupa plików.

```
group                 OK  WRONG MISSING   source to supply
bullhead             257      0      0
clark                138      0      0
lumia                 78      0      0
...
```

| Słowo | Znaczenie | Co zrobić |
|---|---|---|
| **OK** | plik jest i suma jest dobra | nic |
| **MISSING** | pliku nie ma | uruchom ponownie ze źródłem podanym po prawej |
| **WRONG** | plik jest, ale to nie ten oczekiwany | usuń go i uruchom ponownie, albo zobacz Rozwiązywanie problemów |
| **REFUSED** | skrypt znalazł plik w Twoim źródle, ale to inna wersja | zdobądź dokładną wersję z kroku 1 |

Ostatnia linia mówi, co robić dalej. Pełna lista problemów jest zapisana w `extract/last-report.txt`.

Skrypt kończy się jednym z kodów: `0` wszystkie pliki OK, `2` brakuje czegoś, co skrypt umie
wytworzyć (uruchom ponownie z kolejnymi źródłami), `3` wszystko, co skrypt umie wytworzyć, jest OK,
ale kilka plików (oznaczonych `camera-modified` i `unknown`) wymaga jeszcze pracy ręcznej,
patrz [../extract/sources.md](../extract/sources.md), „Known gaps”.

### Aplikacja IMS (jedno dodatkowe polecenie, później)

Aplikację do rozmów przez LTE (`ims.apk`) trzeba przerobić na Androida 12L. Do tego potrzebny jest
zbudowany framework, więc da się to zrobić dopiero po pierwszej budowie, która wytworzy jary frameworka.
Skrypt zapisał już plik wejściowy jako `extract/out/ims-input/ims.apk`. Po pierwszej budowie uruchom:

```
IMS_APK_INPUT=$PWD/extract/out/ims-input/ims.apk python3 -I ims/port_ims_apk.py
```

(`IMS_APK_INPUT` wymaga jednolinijkowej zmiany w `port_ims_apk.py`, zaproponowanej przez autorów w
`patches/`. Dopóki jej nie zastosujesz, skopiuj plik do `downloads/bullhead-opm3/ims/ims.apk`,
w folderze o jeden poziom nad korzeniem Twoich źródeł.) Potem uruchom jeszcze raz
`./extract/extract-all.sh --verify-only`. Wiersz `ims-derived` powinien mieć wszystko OK.

### Czego NIE wyciągamy

Każda Lumia 950 ma własną kalibrację aparatu (cieniowanie obiektywu, balans bieli, autofokus, dane
układu NVM/OTP) i własną kalibrację modemu. ROM czyta je z **Twojego telefonu w czasie działania**.
Nigdy nie są kopiowane, nie są przechowywane w tym drzewie i nie są publikowane. Nie musisz nic robić.

---

## Rozwiązywanie problemów

**`7z: command not found` / „7z is needed”**
Zainstaluj 7-Zip (`sudo apt install p7zip-full`, `sudo pacman -S 7zip`, `sudo dnf install p7zip`).

**`the factory zip is not bullhead-opm3.171019.014`**
Pobrałeś inną wersję Nexusa 5X. Pobierz dokładnie `OPM3.171019.014`.

**`REFUSED ... wrong version of the source`**
Suma pliku w Twoim źródle nie jest oczekiwana. Dla Clark uruchom jeszcze raz linię
`git checkout e7d7ee73... -- clark` z kroku 1.2. Dla obrazu Nexusa pobierz dokładnie `OPM3.171019.014`.

**`WRONG`/`REFUSED` dla wielu plików `lumia`**
Model telefonu albo wersja Windows różni się od RM-1104, kompilacja 10586, której użyli autorzy.
Pliki nie są wymienne. Najbardziej wrażliwe są pliki `.dcc` aparatu, OIS i `*-mapped.bin`.

**`lcm: the Python package "unicorn" is missing`**
Uruchom `python3 -m pip install --target extract/.pylib unicorn` (krok 1.5) i włącz skrypt ponownie.
Potrzebują go dwie tabele kolorów i trzy generowane nagłówki aparatu (wymagane do budowania).

**`MISSING ... windows-icaros-mapped.bin` lub `windows-crt-mapped.bin`**
Skrypt nie znalazł `Icaros.dll` albo `msvcr120.dll`. Są w `Windows\System32`. Dodaj ten folder przez `--lumia`.

`msvcr120.dll` jest zapisany przez Windows w postaci skompresowanej. Jeśli kopiujesz go 7-Zipem pod Linuksem, zostaw
obok dodatkowy plik `msvcr120.dll:WofCompressedData`: skrypt sam go rozpakuje. Kopia zrobiona w Windows jest już rozpakowana.

**`No space left on device`**
`--bullhead` potrzebuje około 4 GB w `extract/.work`. Użyj `--work /duzy/dysk/tmp`.

**`error: ... not a git repository` przy klonowaniu Clark**
Użyj dokładnie linii z kroku 1.2. Nie dodawaj `--depth 1`; commit jest starszy niż koniec gałęzi.

**Telefon nie pojawia się jako dysk**
Użyj dobrego kabla USB, innego portu USB i sprawdź, czy WPinternals pokazuje „Mass Storage Mode”.
Na Linuksie po podłączeniu uruchom `dmesg | tail`.

**Skrypt pisze `Not finished`, a podałem wszystkie źródła**
Spójrz na listę `Problems`. Jeśli są tam tylko `camera-modified` lub `unknown`, to znana luka
(kod wyjścia `3`), a nie Twój błąd.

**Gdzie jest pełny log?** `extract/last-report.txt`. Opcja `--keep-work` zostawia folder roboczy.

---

## Najczęstsze pytania

**Dlaczego nie możecie po prostu dołączyć tych plików?**
Należą do Qualcomma, Microsoftu/Nokii, Motoroli, LG i Google. Nie mamy licencji, żeby je komukolwiek
przekazywać. Część z nich skopiowano z telefonu, co jeszcze bardziej to komplikuje.
Możemy publikować nasze skrypty i listę sum SHA-256. Z sumy nie da się odtworzyć pliku.

**Czy to bezpieczne dla mojego telefonu?**
Skrypt tylko czyta Twoje źródła i zapisuje w drzewie budowy. Jedyny krok, który dotyka telefonu, to
krok 1.3 (odblokowanie i tryb pamięci masowej). Zrób kopię zapasową i rób to na własne ryzyko.

**Czy potrzebuję wszystkich źródeł?**
Do pełnej budowy tak. Możesz zacząć od jednego źródła i dodać pozostałe później.

**Po co lista sum?**
Żebyś wiedział, że pliki są właściwe. Zła wersja jednej biblioteki może sprawić, że telefon się
nie uruchomi albo aparat się wysypie, a błąd będzie trudny do znalezienia.

**Czy mogę użyć obrazu Nexusa z inną wersją Androida?**
Nie. Pliki muszą być identyczne bajt w bajt.

**Czy skrypt może zniszczyć moje pliki?**
Zapisuje tylko w `vendor/msft/talkman/proprietary/`, `ims/prebuilt/`, `extract/` oraz wygenerowane
pliki drzewa urządzenia (te oznaczone `@device/` w `extract/sha256-manifest.txt`).
Istniejące, poprawne pliki nie są ruszane.
