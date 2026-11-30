# Edytor poziomów

Program, który otwiera plik poziomu, pokazuje jego encje ([scene.md](scene.md)) i rzeczy postawione ręcznie, pozwala je dodawać, przesuwać, obracać, skalować i zmieniać składowa po składowej, cofa i ponawia, i zapisuje poziom z powrotem jako ten sam tekst, który czyta i pisze agent. Wszystko, co robi, jest poleceniem: jego okna i agent uruchamiają te same polecenia, z tym samym wynikiem.

Nagłówki: `poligon/editor/editor.h` (dokument i program), `poligon/editor/commands.h` (polecenia), `poligon/editor/connection.h` (działający edytor sterowany przez inny program). Biblioteka: `poligon_editor` (obszar `editor`, strona narzędzi: wydana gra go nie linkuje). Programy: `tools/editor` (`editor.exe`), `tools/project_tool` (`poligon.exe`, z `editor-command`). Przykłady: `examples/editor/editor`, `examples/editor/commands`.

**Stan (2026-11-30): zrobione** jako krok B planu autora (2026-11-17) i etapy 1 i 3 z [editor_roadmap.md](editor_roadmap.md): warstwa poleceń, połączenie lokalne, okna dokowane, pliki, konsola, historia, lista poleceń, odzyskiwanie po awarii; wiele encji naraz, kopiowanie i wklejanie, przyciąganie, szukanie, to, co widać nad sceną, pytania o nią, sprawdzenie poziomu. Uchwyty: ImGuizmo 1.10 (MIT, Cedric Guillemet; zależy tylko od Dear ImGui; z vcpkg), zatwierdzone przez autora 2026-11-17 zamiast własnych uchwytów. Okna dokowane: gałąź Dear ImGui z dokowaniem (MIT), zatwierdzona 2026-11-30.

## Program

```
editor PROJEKT.poligon                                  (projekty gier: project.md)
editor --level PATH --assets COOKED[;COOKED] --asset-list assets.txt --prefabs FOLDER --land FOLDER --game GRA.exe
editor PROJEKT.poligon --headless --commands skrypt.txt --ticks 1        (skrypt, potem koniec)
editor PROJEKT.poligon --headless --serve                                (odpowiada na poligon editor-command aż do editor.quit)
```

- Okna są dokowane, przesuwane i zamykane myszą; układ jest trzymany w `layout.ini` w folderze danych edytora (`--data FOLDER`; domyślnie `.poligon_editor` projektu, a bez projektu obok programu). Windows, Reset layout układa je od nowa.
- **Scene**: obraz, rysowany do celu renderowania wielkości okna. Kliknięcie zaznacza to, co jest pod kursorem (prostopadłościan wokół modelu albo kształtu; encje, które same nic nie rysują, to małe niebieskie sześciany, zaznaczona żółta); uchwyt przesuwa (W), obraca (E) albo skaluje (R) zaznaczenie, w osiach świata albo encji (menu View). Rzecz postawiona ręcznie przesuwa się po x i z, obraca wokół y i skaluje równo. Zaznaczone ma wokół siebie linię, także tam, gdzie coś je zasłania (liść wycinany liczy się całą swoją kartą).
- **Wiele naraz**: Ctrl albo Shift z kliknięciem, na scenie albo w drzewie, zaznacza jedną więcej albo mniej; Ctrl+A wszystkie z wierzchu. Uchwyt przesuwa, obraca i skaluje wszystkie względem tej, na której jest; wartość zmieniona w inspektorze trafia do wszystkich, które mają ten komponent; usuwanie, powielanie, kopiowanie, wycinanie i wklejanie (Ctrl+C, X, V: tekst w schowku, także między edytorami) działają na wszystkich. Polecenia przyjmują kilka ścieżek oddzielonych spacjami.
- **Miejsca**: View, Move in steps (albo przytrzymany Ctrl) przesuwa uchwyt krokami siatki i stopni z `view.snap`; Stay on the ground trzyma przesuwane na lądzie albo na tym, co pod nim; End (`entity.drop`) stawia zaznaczone na ziemi, `entity.snap` na siatce.
- **Nad sceną** (View; `view.show`): kolizje i postacie, zasięg świateł, to, co widzą kamery, nazwy.
- **Level**: szukanie (nazwy, prefaby, komponenty, wartości; `entity.find`) i encje jako drzewo: kliknięcie zaznacza, przeciągnięcie jednej na drugą wkłada ją pod nią, na „drop here: top level” wyjmuje na wierzch; poniżej rzeczy postawione ręcznie.
- **Inspector**: nazwa zaznaczonej encji, jej prefab, każdy komponent z kontrolką na składową (liczby i wektory się przeciąga, wartości logiczne zaznacza, wyliczenia i assety to listy, obroty to kąty w stopniach, kolory próbnik koloru, wszystko inne tekst), krzyżyk przy komponencie go usuwa, „add a component” dodaje. Opis i zakres składowej są jej podpowiedzią. Model albo dźwięk upuszczony na składową z assetem ją ustawia.
- **Prefaby** ([scene.md](scene.md)): okno Level pokazuje to, co zrobił prefab, przygaszone; zmienia się to, usuwa i dokłada do tego jak do wszystkiego. Prawy przycisk: Save as prefab (albo jako wariant), Open prefab, Unpack; encja przeciągnięta na Files, Prefabs zapisuje się jako prefab. Inspektor zaznacza na niebiesko wartości inne niż w prefabie (prawy przycisk: Apply albo Revert jednej) i wymienia zmiany z Apply i Revert dla każdej i dla wszystkich. Open prefab otwiera jego plik w miejsce poziomu, Back to the level wraca. Plik prefabu zmieniony przez inny program jest czytany w ciągu około sekundy, także bez okna; taki, którego nie da się odczytać, niczego nie zmienia. Polecenia: `prefab.list`, `get`, `changes`, `save`, `apply`, `revert`, `unpack`, `open`, `close`, `refresh`; `change=` bierze jedną zmianę (`ShapeRenderer.color`, `SoundSource`, `without_child lid`, `entity coins`), bez niego wszystkie.
- **Material** ([scene.md](scene.md)): materiał na kuli, jego wartości, tekstury i parametry jego shadera; to, czego nie ustawia, jest szare, x zabiera wartość. Suwak pokazuje zmianę od razu, a plik zapisuje po puszczeniu; undo i redo w tym oknie są dla materiałów, nie dla poziomu. Materiały przeciąga się z Files na encje albo daje zaznaczonym. **New shader** tworzy `shaders/NAZWA.material.hlsl` i buduje go; shader zapisany w dowolnym edytorze jest w ciągu około sekundy budowany znów i rysuje to, co go używa, a zepsuty zostawia stary i daje błędy (plik i wiersz) w Problems. Polecenia: `material.list`, `describe`, `new`, `set`, `undo`, `redo`, `show`, `picture`, `entity.set_material`, `shader.list`, `new`, `build`, `status`.
- **Files**: poziomy, prefaby, materiały, modele i dźwięki projektu oraz jego folder, z małymi obrazkami prefabów, modeli i plików graficznych. Poziom otwiera się podwójnym kliknięciem; pozostałe przeciąga się na scenę (tam, gdzie kursor spotyka grunt) albo stawia w środku widoku podwójnym kliknięciem; z Shiftem model staje się rzeczą postawioną ręcznie.
- **Console**: co polecenia zrobiły i co się nie udało, także te od innych programów, oraz wiersz do wpisania polecenia (strzałki w górę i w dół przywracają wpisane wcześniej). **Problems**: błędy ostatniego buildu, kliknięcie otwiera plik ([project.md](project.md)), oraz to, co znalazł `level.check`, kliknięcie zaznacza encję. **History**: kroki z tym, kto je zrobił; kliknięcie cofa albo ponawia do danego. **Ctrl+P**: każde polecenie, szukane przez pisanie; o argumenty pyta.
- **Land**: ląd poziomu ([assets.md](assets.md), Ląd poziomu). *Terrain*: nazwa świata (to ona daje poziomowi ląd), rozmiar łaty, start gracza, każde ustawienie generatora. *Ground*: warstwy podłoża. *Plants*: reguły roślin i pokrycia. *Water*: wygląd jezior. Woda i rośliny zmieniają się od razu (rośliny po puszczeniu myszy); teren i warstwy podłoża po naciśnięciu **Build**: ląd jest generowany na własnym wątku, a stary nadal widać, potem znika na czas cięcia nowego na łaty. Poziom bez świata ma zamiast tego **Add land**: świat nazwany jak plik poziomu, 1 x 1 km wzgórz z zagłębieniem, trawą i kwiatami, budowany od razu; encje trafiają na jego środek, a gdy jest zbudowany, są razem podnoszone na niego (na najwyższy ląd pod którąkolwiek, więc żadna nie jest w ziemi i zostają względem siebie tak, jak były). Jedno cofnięcie zabiera całość. Miejscem wypieku jest folder `land` projektu albo `--land`; bez obu wypieczony ląd jest tylko czytany, z `--assets`.
- Klawisze: z przytrzymanym nad sceną prawym przyciskiem myszy mysz rozgląda się, a W/S/A/D latają, E i Q w górę i w dół; środkowy przycisk tylko rozgląda; kółko do przodu i do tyłu; strzałki (albo I/J/K/L, U i O) latają bez przycisku; Shift szybciej. Skróty poleceń są w menu i pod Ctrl+P (Ctrl+Z, Ctrl+Y, Ctrl+S, Ctrl+D, Del, F, F5...).
- To, co zgubiłoby niezapisane zmiany, najpierw pyta, zamknięcie okna też. Polecenie, które potrzebuje pliku, a go nie dostało, pyta o niego systemowym oknem. **Play** (`play.run`) buduje kod gry, zapisuje poziom obok edytowanego jako `NAZWA.play.level` i uruchamia moduł projektu (albo grę podaną w `--game`) z `--level` tego pliku (i `--land`).
- Poziom zmieniony na dysku przez inny program jest zauważany w ciągu około sekundy: czytany od razu, gdy tu nic nie jest niezapisane (jeden krok, Ctrl+Z cofa), inaczej edytor pyta. Zapis na zmieniony plik też pyta. Plik, którego nie da się odczytać, niczego nie zmienia.
- **Odzyskiwanie**: gdy są niezapisane zmiany, kopia poziomu jest zapisywana co 30 sekund w `autosave/` folderu danych (nie w trakcie przeciągania). Edytor, który kończy się normalnie albo zapisuje, ją usuwa. Następny edytor, który otworzy poziom i znajdzie kopię po edytorze już niedziałającym, pyta: wziąć kopię (jeden krok, Ctrl+Z wraca do pliku) czy ją wyrzucić.
- Komentarze i puste wiersze pliku zostają przy zapisie: każdy przed wierszem, przed którym stał (`KeepLevelComments`).
- `--camera X,Y,Z,OBRÓT,POCHYLENIE` ustawia widok (stopnie jak w wolnej kamerze: obrót 0 patrzy wzdłuż -Z, 90 wzdłuż -X); Y zaczęte od + to metry nad gruntem.
- Edytor nie uruchamia systemów sceny ani gry: podczas edycji nic nie spada ani nie gra; modele skórowane stoją w pozie spoczynkowej, dzieci na kościach w miejscu kości w tej pozie.
- Komponenty projektu pochodzą z jego modułu, który edytor buduje, wczytuje i wymienia ([project.md](project.md)). Gra bez projektu buduje własny edytor: program, który woła `RunEditor` z `EditorConfig::register_components` (i `level_words` dla wierszy, które czyta sama). `Scene::Describe("Deer.speed", "Meters per second.", 0, 20)` daje składowej podpowiedź i zakres.

## Polecenia

```
poligon editor-command entity.add_prefab prefab=crate position="3 0.5 2"
poligon editor-command --json entity.set entity=sign member=Transform.position value="-3 2.5 -8"
poligon editor-command describe name=entity.
poligon editor-command view.picture path=shot.png position="0 +2 8" turn=0 tilt=-5
```

- Polecenie ma nazwę i nazwane argumenty, `NAZWA=WARTOŚĆ`; wartość ze spacjami stoi w cudzysłowie (w środku `\"`, `\\` i `\n`). Ten sam wiersz działa w konsoli, w skrypcie, z `poligon editor-command` i z kodu (`EditorCommands::Run`). Encje nazywa się ścieżką, `tower/flag`; encja bez nazwy to `#N` wśród rodzeństwa. Co pominięte, jest brane z zaznaczenia.
- `describe` wypisuje polecenia z argumentami i komponenty ze składowymi, typami, wartościami domyślnymi, wartościami, zakresami i opisami; `describe name=Light` albo `name=entity.` tylko te. Opis polecenia jest też podpowiedzią jego przycisku.
- Wynik mówi, co się zmieniło, składowa po składowej, przed i po. Błąd podaje powód, argument, plik i wiersz, jeśli są, oraz to, co byłoby dobre. Tekst dla ludzi; z `--json` jeden wiersz JSON: `ok`, `command`, `message`, `error` (`reason`, `argument`, `file`, `line`, `allowed`), `changes` (`what`, `where`, `before`, `after`), `data`. Polecenie, które się nie udało, niczego nie zmienia.
- Rodzaje: *change* (krok historii, zapisywany), *view* (zaznaczenie, kamera, okna), *file*, *query*. Liczby spoza zakresu składowej odrzuca `entity.set` (poziomy mogą je zawierać).
- **Autorzy i serie.** Historia pamięta, kto zrobił każdy krok: `person` (okna), `ai` (domyślnie z `editor-command`; inny przez `--author NAZWA`), `script`, `another program` (plik zmieniony na dysku). Kolejne kroki jednego autora, który nie jest człowiekiem, to jedna seria i jedno Ctrl+Z (`history.undo`) cofa ją całą; `history.new_series` albo `--series NAZWA` zaczyna następną; `history.undo steps=N` cofa N kroków. Z zewnątrz nikt nie może być `person`.
- **Encja trzymana przez człowieka** (przeciągany suwak albo uchwyt) jest niedostępna dla wszystkich innych, razem z tym, co nad nią i pod nią. Inna encja jest dostępna: przeciągnięcie człowieka to wtedy dwa kroki, przed i po.
- **Skrypty.** `history.save_commands path=PLIK` zapisuje polecenia kroków historii (`poligon-commands 1`, potem po jednym w wierszu); uruchomione na poziomie takim, jak po otwarciu (`commands.run_script` albo `--commands PLIK`), dają ten sam poziom co do bajtu. Przeciągnięcie jest zapisane jako miejsce, w którym się skończyło.
- Co można zobaczyć: `view.picture` (PNG z widoku, skądkolwiek albo z kamery encji, domyślnie po 8 klatkach, żeby ekspozycja się ustaliła; z `labels=1` nazwy nad encjami, a w odpowiedzi ich prostokąty w pikselach; `colliders`, `lights`, `cameras`, `outline` jak w oknie), `picture.compare` (ile pikseli dwóch obrazów się różni, gdzie, o ile, i obraz tych różnic), `view.pick` (encja albo rzecz pod punktem obrazu i grunt w tym miejscu), `window.picture` (całe okno), `entity.get`, `entity.list`, `object.list`, `land.get`, `land.status`, `level.text`, `editor.info`. W liczbach: `entity.bounds`, `entity.distance`, `scene.near`, `scene.ray`, `scene.ground`, `scene.statistics`.
- **`level.check`** szuka brakujących assetów (modele, dźwięki, prefaby, tekstury podłoża, plik wyglądu), encji i postaci pod ziemią, brył, które zaczynają ponad 2 cm w sobie nawzajem albo w ziemi (gdy jedna z nich jest dynamiczna: rozrzuciłoby je), wartości, które nie są liczbami albo są poza zakresem, i tego, z czym scena nic nie robi (bryła bez kształtu albo pod rodzicem, kość bez modelu, brak kamery albo kilka). Każdy problem ma rodzaj, encję i to, czy jest błędem, czy może być zamierzony.
- **Połączenie** to nazwany potok Windows, `\\.\pipe\poligon-editor-PROCES`, który może otworzyć tylko użytkownik uruchamiający edytor i który odmawia sieci. Edytor z oknem ma go zawsze, bez okna z `--serve`. Przy kilku edytorach wybiera `--pid` albo `--project`; `--list` je pokazuje. Kod wyjścia `editor-command`: 0 zrobione, 1 polecenie się nie udało, 2 brak edytora albo zła linia poleceń. Żądania są obsługiwane po jednym, na początku klatki.

Dodawanie: `commands.Add({nazwa, tytuł, opis, rodzaj, parametry, skrót, run})` w `document_commands.cpp` (wystarcza dokument) albo `app_commands.cpp` (potrzebny program). Jego przycisk to `ui_.Button("nazwa", {argumenty})` (`command_ui.h`); test `editor_buttons_have_commands` nie przepuszcza zwykłego przycisku ImGui, pozycji listy ani klawisza, który nie mówi w swoim wierszu, jakie polecenie uruchamia, albo że zmienia tylko to, co widać.

## EditorDocument

```cpp
poligon::EditorDocument document(services, poligon::MakePrefabFolderSource("prefabs"), register_game_components);
document.Open("levels/reserve.level", error);
poligon::EditorCommands commands(document);
const poligon::CommandResult result = commands.Run("entity.add name=crate position=\"3 0.5 2\"", "script");
```

Polecenia stoją na funkcjach dokumentu, które można też wołać wprost (taki krok nie ma polecenia, a `history.save_commands` to mówi):

- Plik: `New`, `Open`, `OpenText`, `Save`, `SaveAs`, `GetText` (cały plik tak, jak by się zapisał, z zachowanymi komentarzami), `GetLevelText`, `ReplaceText`, `IsDirty`, `IsChangedOnDisk`, `Reload` (zmieniony plik, jako jeden krok), `KeepOverDisk`; `Save` odmawia zapisu na plik zmieniony przez inny program, chyba że każe się nadpisać.
- Encje po ścieżce: `FindEntity`, `GetEntityPath`. Zaznaczenie: `Select`, `SelectObject`, `ClearSelection`, `Pick(ray)` (najbliższa encja albo rzecz postawiona ręcznie, w którą trafia promień).
- Zmiany, każda jako jeden krok do cofnięcia: `AddEntity`, `AddPrefab`, `DeleteSelection`, `DuplicateSelection` (w tym samym miejscu, pod tym samym rodzicem, z wolną nazwą), `SetMember` (tekst jak w pliku poziomu), `AddComponent`, `RemoveComponent` (nie `Transform`), `Rename` (odmowa, gdy rodzeństwo ma tę nazwę, albo dla spacji, kropki lub dwukropka), `Reparent` (zachowuje miejsce w świecie; odmowa pod samą siebie), `AddObject`, `SetObject`, `SetTransform`, `SetTerrainSetting`, `SetWaterSetting`, `SetWorldSettings`, `SetPlayerStart`, `SetGroundLayers`, `SetPlantRules`. `BeginChange` i `EndChange` robią ze wszystkich zmian między nimi jeden krok (`EditorStep`: opis, autor, seria, polecenia); `CancelChange` je wycofuje.
- `Undo`, `Redo` (cała seria naraz), `UndoSteps`, `RedoSteps`, `GetHistory`, `GetRedoHistory`. Krok trzyma cały poziom jako tekst (i to, co było zaznaczone): cofnięcie czyta ten tekst z powrotem, więc uchwyty encji wzięte przed cofnięciem albo ponowieniem należą do usuniętych encji (trzeba je znaleźć znów po ścieżce albo przez zaznaczenie). Proste i dokładne; kosztuje odczyt poziomu na każde cofnięcie (dobre dla setek encji, wolne dla dziesiątek tysięcy).
- `GetWorldTransform`, `UpdateWorldTransforms` (położenia bez uruchamiania systemów), `GetObjectTransform`.

## Sprawdzone

- `editor_test`: poziom otwiera się bez zmian; dodanie, zmiana, dwa cofnięcia dają tekst jak po otwarciu co do bajtu, dwa ponowienia przywracają go razem z zaznaczeniem; dziesięć przesunięć w jednej zmianie cofa się naraz; encja wyjęta na wierzch zostaje w swoim miejscu w świecie (z dokładnością 1e-9 m); powielanie, usuwanie, wskazywanie, rzeczy postawione ręcznie; zapisany poziom wczytany do drugiego dokumentu daje ten sam tekst.
- `commands_test`: polecenia jako tekst i z powrotem z dowolną wartością; co się zmieniło; każdy rodzaj błędu z tym, co dozwolone, żaden niczego nie zmienia; autorzy, serie, trzymana encja; 22 polecenia i przeciągnięcie zapisane i uruchomione ponownie dają ten sam poziom; każde polecenie, argument, komponent i składowa silnika mają opis.
- `editor_command_headless`, `editor_command_window`: działający edytor sterowany przez `poligon editor-command` (zmiany, błędy, kody wyjścia, obraz, wskazywanie, skrypty, zapis, poziom zmieniony na dysku, poziom nie do odczytania), zabity z niezapisanymi zmianami i odzyskany przez następny, lista dostępu potoku, zepsute żądania. Drugi z oknem, które startuje zminimalizowane.
- `scene_commands_test`: wiele encji zaznaczonych, zmienionych, przesuniętych, obróconych, skopiowanych i wklejonych, zapisanych i uruchomionych ponownie; ziemia, stosy, siatka; każde pytanie; nazwy i linie na obrazie; sprawdzenie poziomu na dobrym (nic) i złym (każdy rodzaj). `editor_adds_land`: Add land, sprawdzenie nie znajduje nic pod ziemią, jedno cofnięcie.
- `editor_buttons_have_commands`: żadnego przycisku bez polecenia.
- `editor_runs_headless`, `editor_shows_land`: poziom i poziom z lądem rysowane bez okna. `editor_runs_in_a_window`: z oknem przez kilka sekund (`--show-all`): każde okno i zakładka po kolei, lista poleceń, uchwyty na encji i na rzeczy postawionej ręcznie oraz ląd budowany na swoim wątku.
- `editor_camera_test`: mysz i klawisze widoku. `example_editor`, `example_commands`.
- Obejrzane na zrzutach okna (`window.picture`, 2026-11-30): układ, scena z uchwytem, inspektor, historia, lista poleceń, obrazki 23 modeli z `forest_scene` i pliku graficznego. Niesprawdzone testem: przeciąganie myszą i systemowe okna plików (to, do czego prowadzą, to polecenia, a te są sprawdzone).

## Uproszczenia (nazwane)

- Kolizja Mesh jest pokazywana i sprawdzana prostopadłościanem swojego modelu (statyczna nie jest sprawdzana: może być pusta w środku); kapsuły i walce są sprawdzane prostopadłościanem, który leży w ich wnętrzu.
- Wskazywanie, ziemia pod encjami i pytania liczą się po prostopadłościanach wokół encji, nie po trójkątach.
- Linii nad sceną nie zasłania to, co jest przed nimi.
- Edytor buduje shadery materiałów (`*.material.hlsl`); przebiegi renderowania gry buduje jej CMake. Shader, któremu ubyło ścieżek rysowania albo który zaczął lub przestał być przezroczysty, działa po następnym starcie. Rośliny i teren zrobione z shaderem trzymają miejsca swoich wartości, gdy zmienią się jego parametry, aż powstaną znów.
- `material.picture` nie działa z listy poleceń w oknie (trwa wtedy rysowanie klatki).
- Cofanie nie zabiera tego, co polecenie wpisało do pliku prefabu (`prefab.save`, `prefab.apply`): encja jest taka jak przedtem, plik zostaje. Poziom, który używa prefabu i nie jest otwarty, nie jest sprawdzany przy zmianie prefabu; to, co mówi o dzieciach, których już nie ma, jest pomijane przy otwarciu.
- Kliknięcie na scenie zaznacza rzecz z prefabu w całości; drugie kliknięcie jej część.
- To, jaki jest rodzaj rośliny (odległości, wiatr, co zatrzymuje gracza), jest w liście assetów, nie w edytorze.
- Bez podglądu ustawień terenu: Build robi cały ląd (mniejszy `size` jest szybszy). Budowania nie da się przerwać; zamknięcie edytora czeka na jego koniec.
- Każdy zbudowany zestaw ustawień generatora zostawia swój plik w `FOLDER_cache` (około 360 MB dla 6 x 6 km); nic ich nie usuwa.
- Komentarz przed encją, której zmieniono nazwę, przechodzi do następnego wiersza (z nazwy to już inna encja), a komentarze przed jednakowymi wierszami (dwie reguły jednego rodzaju) idą według ich kolejności.
- Poziom jest zapisywany z każdym ustawieniem generatora, także tymi, których plik nie wymieniał.
- Bez okna plik nie jest obserwowany (czyta go `level.reload`).
- Historia i kroki cofania znikają po ponownym otwarciu poziomu albo zamknięciu edytora.
- Obrazki modeli wczytują modele, które zostają na karcie; powstają po jednym na klatkę i nie są trzymane na dysku. Poziom i dźwięk nie mają obrazka.
- To, które okna są zamknięte, nie jest pamiętane (przy następnym starcie są znów otwarte).
- To, co `land.build` albo cofnięcie robi z plikami lądu, nie jest krokiem.
