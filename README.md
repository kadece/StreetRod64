# StreetRod64

Natywny port gier Street Rod, Street Rod SE i Street Rod 2 (DOS) na Windows x64,
bez emulatora. Gra będzie korzystać z oryginalnych plików danych, które
użytkownik ma u siebie; repozytorium ich nie zawiera.

Plan prac: dokument „Street Rod Win64 – plan portu” w projekcie.

## Stan

Etap 1 (formaty danych):

- `srtool unpack` zdejmuje z SR.EXE kompresję Microsoft EXEPACK, żeby plik
  dało się otworzyć w Ghidrze.
- `srtool list` / `srtool export` czyta archiwa grafik LIB i zapisuje obrazki
  jako PNG (SR1, SE i SR2; sprite'y CGA z przezroczystością).
- `srtool snd` / `srtool mus` / `srtool mus2mid` czyta muzykę AdLib ze
  Street Rod 2 (bank instrumentów MSR.SND, utwory *.MUS) i zamienia utwory
  na MIDI do odsłuchu.
- `srviewer` to przeglądarka grafik na SDL3: pełny ekran, wybór rozdzielczości
  pełnoekranowej i trzy tryby skalowania. To pierwszy kawałek warstwy
  platformowej gry.

Ekran tytułowy po dekodowaniu zgadza się z DOSBoxem co do piksela.

## Budowanie

Wymagania: CMake 3.20+, kompilator C11 (MSVC 2022 albo GCC/Clang). SDL3 jest
pobierane automatycznie, jeśli nie ma go w systemie.

```
cmake -S . -B build
cmake --build build --config Release
ctest --test-dir build -C Release
```

Testy na prawdziwych plikach gry: ustaw `SR_GAME_DIR` na folder z SR1, SE
albo SR2 przed `cmake`.

## Użycie

```
srtool unpack C:\gry\SR1\SR.EXE SR1_unpacked.exe
srtool export C:\gry\SR1\LIB2 obrazki
srviewer C:\gry\SR1\LIB1 C:\gry\SR1\LIB2
srtool snd C:\gry\SR2\MSR.SND
srtool mus C:\gry\SR2\MSRBEG.MUS events
srtool mus2mid C:\gry\SR2\MSRBEG.MUS C:\gry\SR2\MSR.SND msrbeg.mid
```

Klawisze w `srviewer`: strzałki lewo/prawo – obrazek, PgUp/PgDn – plik,
F11 lub Alt+Enter – pełny ekran, R – następna rozdzielczość pełnoekranowa,
S – skalowanie (4:3, całkowite, rozciągnięte), Esc – wyjście.

## Pliki gry

Grafiki, dane i kod gier są chronione prawem autorskim. Nie commitujemy
plików gry ani niczego z nich wyciągniętego lub zdekompilowanego, dopóki
repozytorium jest publiczne.
