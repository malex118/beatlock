# BeatLock - plugin FFGL Resolume untuk deteksi BPM dan downbeat

Sumber FFGL (Windows) yang mendengarkan audio komputer, mencari tempo dan beat 1, lalu
menampilkannya dan, bila Anda mau, mengatur tempo Resolume lewat OSC. Terinspirasi oleh
Pulse 2 (Hybrid Constructs), tetapi ini kode independen dan tidak berafiliasi dengan mereka.

## Status

| Bagian | Status |
|---|---|
| `BeatEngine.h` (deteksi BPM, fase, downbeat, tap, half/double) | Diuji (lihat di bawah) |
| `Osc.h` (pengirim OSC) | Diuji lewat UDP loopback |
| `WasapiCapture.h` (audio sistem Windows) | **Belum dikompilasi atau dijalankan** |
| `BeatLockPlugin.cpp` (FFGL + shader) | **Belum dikompilasi atau dijalankan** |

Dua bagian terakhir ditulis tanpa FFGL SDK dan tanpa Windows. Harapkan perbaikan kecil saat
kompilasi pertama (nama kelas atau method SDK, GLSL). Engine-nya sendiri tidak bergantung
pada SDK, jadi logika deteksinya tidak ikut berubah.

Hasil uji engine (musik sintetis: kick, snare di 2 dan 4, hi-hat offbeat, 48 kHz):

- 90, 100, 120, 128, 140, 150 BPM: error tempo < 0.1 BPM, error fase <= 0.015 beat, posisi beat dalam bar benar.
- Ganti lagu 120 -> 150 BPM dengan downbeat di posisi lain: terkunci ulang dalam 6 detik, downbeat benar.
- 174 BPM terbaca 87 (ambigu oktaf); pakai tombol **Double**.
- Belum diuji dengan musik nyata. Musik asli lebih sulit (tanpa kick, tempo berubah, swing).

## Build

Perlu Windows, Visual Studio 2019+ dan CMake.

```
git clone https://github.com/resolume/ffgl
cmake -S . -B build -DFFGL_SDK_DIR=C:/path/ke/ffgl
cmake --build build --config Release
```

Salin `BeatLock.dll` ke `Documents\Resolume Arena\Extra Effects`, lalu mulai ulang Resolume.
Plugin muncul di Sources sebagai **BeatLock**.

Tes engine bisa dijalankan tanpa SDK di OS apa pun:

```
cmake -S . -B build && cmake --build build && ctest --test-dir build
```

## Parameter

| Parameter | Fungsi |
|---|---|
| Red / Green / Blue | Warna tepi, kotak beat, dan angka BPM |
| Edge | Lebar tepi yang berkedip |
| Tap | Tap tempo. Selalu menang atas detektor; sesudahnya BPM hanya boleh bergerak +-10 dari hasil tap |
| Resync Bar | Tandai posisi sekarang sebagai beat 1. Bertahan sampai Auto atau ganti lagu |
| Auto | Lepas tap dan resync, kembali ke deteksi otomatis |
| Half / Double | Kunci oktaf bila lagu terbaca dua kali lebih cepat atau lambat dari rasanya |
| Beats per Bar | 2 sampai 8 (default 4) |
| Use Input Device | Aktif: mic / line in. Mati: audio sistem (loopback) |
| Send Tempo | Kirim BPM ke Resolume lewat OSC (default aktif) |
| Send Bar Sync | Kirim resync ke Resolume tiap downbeat (default mati) |

Tampilan: tepi layar berkedip tiap beat (downbeat lebih terang). Tepi meredup saat deteksi
belum yakin. Kotak di bawah menunjukkan beat ke berapa dalam bar. Angka di atas adalah BPM,
`---` bila belum terkunci.

## Menghubungkan ke Resolume (OSC)

1. Resolume: Preferences > OSC, aktifkan OSC Input. Port default 7000.
2. **Send Tempo** sudah aktif secara default.
3. Host dan port bisa diubah lewat variabel lingkungan `BEATLOCK_OSC_HOST` dan `BEATLOCK_OSC_PORT`.

**Verifikasi sebelum tampil:** alamat OSC (`/composition/tempocontroller/tempo`, `.../resync`) dan
penskalaan tempo (nilai 0..1 untuk rentang 20..500 BPM) saya tulis dari pemahaman saya tentang
pemetaan OSC Resolume 7, belum dicek di Resolume asli. Kalau tempo meleset, ubah
`kTempoNormalized` dan alamatnya di bagian atas `BeatLockPlugin.cpp` (cek alamat sebenarnya di
Shortcuts > OSC). Uji dengan Send Tempo dulu sebelum dipakai di pertunjukan.

## Cara kerja singkat

1. FFT 2048 titik, hop 512. Onset dari spectral flux (log) untuk tempo; flux linear di 30-160 Hz untuk downbeat.
2. Autokorelasi onset (8 detik, bobot lebih besar untuk audio terbaru) memberi tempo kasar.
3. Tiap kandidat oktaf (x1, x1/2, x2) dalam 80-175 BPM dicocokkan ke grid beat dengan pencarian halus periode dan fase.
   Yang tercepat dengan bukti >= 80% dari terbaik dipilih.
4. Grid dijaga dengan koreksi fase halus. Tempo berubah > 3% selama 3 analisis berarti ganti lagu, sehingga grid dan riwayat downbeat diulang.
5. Downbeat: rata-rata energi bass di tiap posisi bar; posisi tertinggi (dengan histeresis 15%) adalah beat 1.

## Yang tidak ada dibanding Pulse 2

Ableton Link, MIDI, grandMA3, PulseNet, macOS, dan kontrol lewat MIDI/OSC masuk. Semua itu belum dibuat.
Latensi capture WASAPI tidak dikompensasi; kalau kedipan terasa terlambat, geser
`kPhaseShiftFrames` di `BeatEngine.h` (satuan frame, 1 frame ~ 10.7 ms).

## Batasan yang diketahui

- Hanya 4/4 yang diuji. Meter lain (3/4, 6/8) belum diverifikasi.
- Deteksi downbeat bergantung pada kick/bass yang lebih kuat di beat 1. Lagu tanpa pola itu bisa salah; pakai **Resync Bar**.
- Ambigu oktaf (mis. 87 vs 174) tidak bisa diselesaikan otomatis; pakai Half/Double.

## BeatLockLink.exe (Ableton Link)

Aplikasi jendela Windows terpisah (layar BPM tujuh segmen, titik beat, tombol HALF / TAP / DOUBLE). Mendengarkan audio (audio sistem atau input), memakai engine
yang sama, lalu mengirim tempo, dan bila diminta fase bar, ke sesi **Ableton Link**. Resolume
yang Link-nya aktif ikut tempo itu. Tidak perlu OSC, tidak ada tebakan skala nilai.

```
BeatLockLink.exe                 tempo saja, audio sistem
BeatLockLink.exe --phase         tempo + downbeat audio = beat 1 di Link
BeatLockLink.exe --input         pakai mic / line in
BeatLockLink.exe --offset 40     majukan Link 40 ms (kompensasi latensi)
BeatLockLink.exe --color FF3DCB  warna tepian (default cyan); --noedge mematikannya
```

Jendela utama berukuran mini tetap (200 x 200, mengikuti skala layar Windows) dan tidak bisa
diubah ukurannya. Judul jendela menampilkan jumlah peer Link; sumber audio dan detail lain ada
di Pengaturan.

### Pengaturan

Klik kanan lalu **Pengaturan...** (atau tekan **S**). Halamannya:

- **Audio**: pilih sumber (audio sistem atau input) dan perangkat tertentu dari daftar, meter level,
  dan gain input -20 sampai +30 dB. Audio sistem menangkap apa pun yang diputar komputer (layer
  Resolume, media player). Input memakai mic atau line in.
- **Link**: Ableton Link aktif/mati, jumlah peer dan tempo Link, sinkron fase bar, offset latensi
  (-200 sampai +200 ms), quantum (Auto = sama dengan beat per bar).
- **Tampilan**: beat per bar, bingkai berwarna on/off, warna bingkai, selalu di atas.

Pengaturan tersimpan otomatis di `%APPDATA%\BeatLock\settings.ini`. Opsi baris perintah menimpa
pengaturan tersimpan hanya untuk sesi itu. Jika perangkat yang dipilih tidak ada lagi, aplikasi
memakai perangkat default.

Empat blok bingkai miring (atas, kanan, bawah, kiri) menyala bergantian, satu blok penuh per
beat: dengan 4 beat, beat 1 = atas, 2 = kanan, 3 = bawah, 4 = kiri. Blok aktif berkedip lalu
meredup, dan downbeat paling terang. Jumlah beat lain membagi bar rata ke empat blok.
Warna dan on/off ada di menu klik kanan.

Klik HALF / TAP / DOUBLE di jendela. Klik kanan membuka menu (phase, resync, auto, beat per bar,
input, selalu di atas). Tombol keyboard: T tap, R resync bar, A auto, H half, D double,
P phase on/off, I ganti input/loopback, + dan - beat per bar. Jumlah peer Link dan sumber audio
tampil di judul jendela.

Di Resolume aktifkan Ableton Link di panel tempo. Windows Firewall akan bertanya saat pertama
dijalankan; izinkan jaringan privat supaya Link bisa menemukan peer.

`--phase` memakai `forceBeatAtTime`, yang memindahkan grid beat untuk semua peer di sesi. Itu
hanya dilakukan sekali saat terkunci, saat R, dan bila melenceng lebih dari 0.12 beat selama
2 detik. Jangan nyalakan bila ada perangkat Link lain yang sudah punya grid sendiri.

Build: `git clone --recursive https://github.com/Ableton/link`, lalu
`cmake -S . -B build -DBEATLOCK_LINK_DIR=C:/path/ke/link` dan build target `BeatLockLink`.
Workflow GitHub Actions sudah melakukannya dan mengunggah artifact `BeatLockLink-exe`.

Status: logika `LinkBridge.h` diuji dengan Link asli (tests/test_link.cpp), tata letak dan hit-test
tombol diuji di `tests/test_ui.cpp` (menulis pratinjau SVG). `BeatLockLink.cpp` sudah berhasil
dikompilasi dengan mingw, tetapi audio WASAPI dan jendelanya belum pernah dijalankan di Windows.

Lisensi: Ableton Link SDK berlisensi GPL v2+ (atau lisensi komersial dari Ableton). EXE yang
dibagikan ke orang lain harus mematuhi syarat itu.
