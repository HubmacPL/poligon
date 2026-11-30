# Edytor: co jest jeszcze do zrobienia

Zaakceptowany plan autora (2026-11-30) pełnego edytora Poligonu, równie wygodnego dla człowieka i dla AI. To, co już jest, opisują [editor.md](editor.md), [project.md](project.md) i [scene.md](scene.md). Zrobiony punkt usuń stąd i opisz w jego dokumencie tematycznym.

## Cel

Grę tworzy się, uruchamia, poprawia i pakuje bez wychodzenia z edytora. Edytor ma jedną warstwę poleceń, a okna i AI są dwoma równymi sposobami jej używania.

## Fakty, na których stoi plan

Przeczytane w kodzie 2026-11-30, poza dwoma oznaczonymi jako historia.

- Biblioteki silnika są statyczne; flecs, SDL3, SDL3_mixer, Jolt, ozz-animation i Assimp to DLL-e. Dear ImGui i ImGuizmo są statyczne. DLL gry dostałby więc własną kopię silnika i Dear ImGui.
- Skryptów nie ma: logika to komponent i system flecs w C++, wkompilowane w grę i jej edytor.
- `ModelRenderer` ma tylko `model` i `visible`. Materiału i shadera nie da się ustawić na encji; shader przypisuje lista assetów.
- Do hot reloadu zasobów istnieją `UnloadModel`, `DestroyTexture`, `DestroyMaterialShader` i cofanie przez odczyt tekstu poziomu. Scena trzyma wskaźniki `LoadedModel` po nazwie, więc zwolniony model trzeba zapomnieć także tam.
- Słońce i wygląd nowej gry są wpisane w `main.cpp` szablonu; edytor czyta plik `render_settings`, ale go nie edytuje.
- Add land ustawia start gracza na (512, 512), środek 1 km lądu, a encje zostawia tam, gdzie były: w rogu mapy (0, 0).
- Folder `_cache` lądu rośnie (ok. 360 MB na komplet ustawień 6 x 6 km) i nic go nie czyści.
- Historia: `model_loading_test_d3d12` pod ASan raz zawisł na 12 h, przyczyna nieznana ([building.md](building.md)).
- Historia: edytor z etapu B przechodził testy bez okna, a w oknie padał ([editor.md](editor.md)).
- Gra próbna: `build/moja_gra` (poza repozytorium).

## Decyzje autora

1. Skrypty na początek tylko w C++. Lua później.
2. Dear ImGui z dokowaniem. Przed zmianą: sprawdzić licencję, opcję w vcpkg dla naszej przypiętej wersji i zgodność ImGuizmo, potem podać wynik.
3. Silnik jako DLL tylko w buildach deweloperskich i tylko jeśli próba z etapu 0 się uda. Wydana gra zostaje linkowana statycznie.
4. Play w osobnym procesie zostaje obok Play w oknie.
5. Poza planem: graf węzłów do shaderów, skrypty wizualne, edytor modelowania, wielu użytkowników, edytor interfejsu gry.

Sprawdzone do decyzji 2 (2026-11-30): imgui 1.92.9 z przypiętego katalogu vcpkg ma opcję `docking-experimental` (tag `v1.92.9b-docking` tego samego wydania, MIT). ImGuizmo 1.10 (MIT) dołącza `imgui_internal.h` i ma kod dla gałęzi z dokowaniem (`IMGUI_HAS_VIEWPORT`); vcpkg przebuduje je na zmienionym Dear ImGui. Jeszcze nie budowane: najpierw trzeba pobrać archiwum źródeł.

## Zasady pracy człowieka i AI

1. Przycisk, skrót i linia poleceń wywołują to samo polecenie (`entity.add`, `prefab.apply`, `build.run`). Test nie przepuszcza przycisku bez polecenia.
2. Działającym edytorem steruje program `poligon editor-command`, tylko lokalnie i bez dostępu z sieci. To samo działa bez okna i ze skryptu. Serwer MCP ewentualnie później, jako warstwa nad tym; nie teraz.
3. Poziomy, prefaby, materiały i pociągnięcia pędzla to tekst o stabilnym zapisie i małych różnicach w git. Nowe formaty w stylu istniejących plików; bez minijęzyka.
4. `describe` wypisuje polecenia, komponenty, pola, zakresy i opisy; te same opisy są podpowiedziami w oknach.
5. Wynik mówi, co się zmieniło. Błąd podaje plik, linię, powód i dozwolone wartości. Konsola dla człowieka, JSON dla AI.
6. AI widzi scenę: zrzut z dowolnej kamery, zrzut z podpisami encji, co jest pod pikselem, liczby, porównanie przed i po.
7. Jedno polecenie sprawdza poziom: brakujące assety, encje pod ziemią, nachodzące kolizje, błędne wartości.
8. Historia zmian podaje autora zmiany. Serię AI cofa jedno Ctrl+Z. Encja przeciągana przez człowieka jest zablokowana dla AI.
9. Zapisany ciąg poleceń odtwarza ten sam poziom.

## Etapy (godziny sesji, razem ok. 125-185)

0. Próba hot reloadu (4-6): mała gra jako DLL, silnik jako DLL, 20 przeładowań z rzędu, także po dodaniu, usunięciu i zmianie typu pola komponentu. Typy i id flecs, kontekst i alokatory Dear ImGui, Jolt, stan globalny, pliki PDB blokujące build, ASan. Poza zwykłym buildem i nie na `main`, dopóki autor nie zdecyduje. Potem stop: wynik, koszt, rekomendacja. Plan awaryjny: gra jako osobny proces, szybki restart z odtworzeniem sceny.
1. Powłoka (12-16, plus 10-15 na warstwę dla AI w etapach 1-3 i 6): warstwa poleceń, połączenie lokalne, describe, historia zmian; dokowane okna z zapamiętanym układem, widok sceny w oknie, przeglądarka plików z miniaturami i przeciąganiem, konsola, systemowe okno plików, lista poleceń pod Ctrl+P, autozapis i odzyskiwanie po awarii.
2. Skrypty i Build (6-9): „New script” tworzy plik z komponentem i systemem; przypisanie w inspektorze; Build w tle zainstalowanymi Build Tools, błędy jako dane i lista otwierająca plik na linii; Play sam buduje; szablon gry dostaje krótki CLAUDE.md.
3. Wygoda (10-14): poprawka Add land (encje na środek lądu i na jego wysokość, jeden krok cofania), wiele encji naraz, obrys, kopiuj i wklej, przyciąganie do siatki i ziemi, szukanie, podgląd kolizji, świateł i kamer, zrzuty z podpisami, pytania o scenę, sprawdzenie poziomu.
4. Prefaby (8-12): zapis encji jako prefab, edycja, zagnieżdżanie, warianty, Apply i Revert, zmienione dzieci.
5. Materiały i shadery (12-18): materiał jako asset, okno z podglądem na kuli, nadpisanie na encji, wybór shadera i parametrów, „New shader”, błędy kompilacji z linią.
6. Hot reload i Play w oknie (20-30): shadery, tekstury, modele i prefaby, potem kod gry; Play, pauza, krok o tick, wybór wartości do zachowania; sterowanie poleceniami: uruchom, N ticków, wejście, zrzut stanu i obrazu.
7. Ląd i wygląd (20-28): pędzle terenu, warstw ziemi i roślin, polany; pociągnięcia jako tekst w osobnym pliku obok poziomu; przeliczane tylko dotknięte łaty; przerywanie budowy lądu; czyszczenie `_cache`; słońce, pora dnia, mgła i woda w edytorze. Mapy wody i wilgoci zostają z generatora (nazwane uproszczenie).
8. Brakujące okna i komponenty (15-25): import i ustawienia modeli, podgląd animacji, cząstki, triggery, dźwięki, ścieżki, siatka nawigacji, klawisze, profiler. Recast/Detour to nowa zależność: zatrzymaj się i zapytaj.
9. Wydanie z edytora (8-12): gotowanie i paczka gry jednym poleceniem, ikona, wersja, test paczki.

## Hot reload: zasady

- Przeładowanie: scena do tekstu, wymiana kodu, odczyt. Pola o tej samej nazwie i typie zostają.
- Nieudany build niczego nie zmienia.
- Wyłączony podczas nagrywania i odtwarzania.
- Pierwsza wersja nie zachowuje prędkości brył ani stanu spoza komponentów; opisz to w dokumentacji.

## Kiedy etap jest ukończony

- Każda funkcja wykonana i sprawdzona bez myszy, z testem i przykładem.
- Edytor uruchomiony także w prawdziwym oknie; test z oknem obejmuje nowe okna.
- Pełny `tools\check.ps1`: `CHECK PASSED`, dokumentacja po angielsku i polsku, commit po angielsku bez Co-Authored-By.
- Krótki raport: co działa, uproszczenia, co autor ma kliknąć sam (najwyżej 5 punktów). Wygody w oknie nie ogłasza się jako potwierdzonej, dopóki autor jej nie potwierdzi.

## Ograniczenia

- Nic nie jest wypychane; żadnych wydań.
- Portu theHunter nie zmienia się ani nie buduje bez zgody; nie może zacząć linkować `poligon_scene`. API silnika tylko się rozszerza, format modeli i wersja cooka zmieniają się tylko po pytaniu.
- Determinizm i zwykłe buildy statyczne działają jak dotąd; domyślne obrazy bez zmian.
- Nowa zależność, pobieranie lub zmiana poza folderem projektu: zatrzymaj się i zapytaj. Folder próbnej gry w `build/` jest w porządku.
- Równolegli agenci dopiero po pytaniu i podaniu kosztu.
- Obciążenie karty zwiększane małymi krokami, testy uruchamiane z `SDL_ASSERT=break`.
