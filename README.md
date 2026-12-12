# StreetRod64

Natywny port gier Street Rod, Street Rod SE i Street Rod 2 (DOS) na Windows x64,
bez emulatora. Gra będzie korzystać z oryginalnych plików danych, które
użytkownik ma u siebie; repozytorium ich nie zawiera.

Plan prac: dokument „Street Rod Win64 – plan portu” w projekcie.

Strona projektu: https://kadece.github.io/StreetRod64/ (źródło w `docs/index.html`,
GitHub Pages z gałęzi `main`, folder `/docs`).

## Stan

Etap 1 (formaty danych):

- `srtool unpack` zdejmuje z SR.EXE kompresję Microsoft EXEPACK, żeby plik
  dało się otworzyć w Ghidrze.
- `srtool list` / `srtool export` czyta archiwa grafik LIB i zapisuje obrazki
  jako PNG (SR1 i SE; SR2 jeszcze nie).
- `srviewer` to przeglądarka grafik na SDL3: pełny ekran, wybór rozdzielczości
  pełnoekranowej i trzy tryby skalowania. To pierwszy kawałek warstwy
  platformowej gry.

Ekran tytułowy po dekodowaniu zgadza się z DOSBoxem co do piksela.

Warstwa platformowa (wirtualny sprzęt PC dla przetłumaczonego kodu gry):

- `srhw` – karty graficzne EGA/VGA, CGA, Tandy i Hercules (z pamięcią
  planarną, zatrzaskami, przełączaniem stron), PIT i przerwanie zegarowe
  niezależne od szybkości procesora, klawiatura (INT 9, INT 16h, getch),
  PC speaker, AdLib (Nuked-OPL3), joystick, mysz, odczyt i zapis plików
  z przekierowaniem zapisów do folderu użytkownika.
- `srplat` – SDL3: okno i pełny ekran, wybór rozdzielczości, skalowanie
  320x200 do monitora (4:3, całkowite, rozciągnięte), dźwięk, pady,
  ustawienia w `streetrod64.ini`.
- `hwdemo` – program testowy, który korzysta ze sprzętu tak jak gra.

Opis: [docs/platform.md](docs/platform.md).

## Budowanie

Wymagania: CMake 3.20+, kompilator C11 (MSVC 2022 albo GCC/Clang). SDL3 jest
pobierane automatycznie, jeśli nie ma go w systemie.

```
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release
```

Testy na prawdziwych plikach gry: ustaw `SR_GAME_DIR` na folder z SR1 albo SE
przed `cmake`.

## Użycie

```
srtool unpack C:\gry\SR1\SR.EXE SR1_unpacked.exe
srtool export C:\gry\SR1\LIB2 obrazki
srviewer C:\gry\SR1\LIB1 C:\gry\SR1\LIB2
hwdemo --fullscreen --res 1920x1080 --scale 4:3
```

Klawisze w grze i w `hwdemo`: Alt+Enter lub F11 – pełny ekran, Alt+R –
następna rozdzielczość pełnoekranowa, Alt+S – skalowanie, Alt+F – filtr,
Ctrl+F11 – zrzut ekranu, Ctrl+F12 – przechwycenie myszy, Esc – zwolnienie myszy
(kliknięcie w okno łapie ją z powrotem). `--help` pokazuje
wszystkie opcje.

Klawisze w `srviewer`: strzałki lewo/prawo – obrazek, PgUp/PgDn – plik,
F11 lub Alt+Enter – pełny ekran, R – następna rozdzielczość pełnoekranowa,
S – skalowanie (4:3, całkowite, rozciągnięte), Esc – wyjście.

## Licencje

Emulator AdLib Nuked-OPL3 (`third_party/nuked-opl3`) jest na licencji
LGPL 2.1+; czcionka 8x8 (`third_party/font8x8`) jest w domenie publicznej.
Szczegóły w [docs/platform.md](docs/platform.md).

## Pliki gry

Grafiki, dane i kod gier są chronione prawem autorskim. Nie commitujemy
plików gry ani niczego z nich wyciągniętego lub zdekompilowanego, dopóki
repozytorium jest publiczne.
