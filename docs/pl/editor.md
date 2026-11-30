# Edytor poziomów

Program, który otwiera plik poziomu, pokazuje jego encje ([scene.md](scene.md)) i rzeczy postawione ręcznie, pozwala je dodawać, przesuwać, obracać, skalować i zmieniać składowa po składowej, cofa i ponawia, i zapisuje poziom z powrotem jako ten sam tekst, który czyta i pisze agent. Każda operacja jego okien to funkcja `EditorDocument`, więc test albo agent robi z kodu to, co autor robi myszą, a wynikiem jest ten sam plik.

Nagłówek: `poligon/editor/editor.h`. Biblioteka: `poligon_editor` (obszar `editor`, strona narzędzi: wydana gra go nie linkuje). Program: `tools/editor` (`editor.exe`). Przykład: `examples/editor/editor`. Test: `tests/editor/editor_test.cpp`; sam program jest uruchamiany bez okna przy każdym checku (`editor_runs_headless`).

**Stan (2026-11-17): zrobione** jako krok B planu autora. Uchwyty: ImGuizmo 1.10 (MIT, Cedric Guillemet; zależy tylko od Dear ImGui; z vcpkg), zatwierdzone przez autora 2026-11-17 zamiast własnych uchwytów.

## Program

```
editor PROJEKT.poligon                                  (projekty gier: project.md)
editor --level PATH --assets COOKED[;COOKED] --asset-list assets.txt --prefabs FOLDER --land FOLDER --game GRA.exe
```

- Okna: **Level** (encje jako drzewo: kliknięcie zaznacza, przeciągnięcie jednej na drugą wkłada ją pod nią, na „drop here: top level” wyjmuje na wierzch; poniżej rzeczy postawione ręcznie), **Inspector** (nazwa zaznaczonej encji, jej prefab, każdy komponent z kontrolką na składową: liczby i wektory się przeciąga, wartości logiczne zaznacza, wyliczenia i assety to listy, obroty są pokazane jako kąty w stopniach, kolory jako próbnik koloru, wszystko inne jako tekst; krzyżyk przy komponencie go usuwa, „add a component” dodaje; rzecz postawiona ręcznie ma x, z, obrót i skalę), **Assets** (prefaby z folderu i modele z listy assetów: kliknięcie dodaje encję, Shift+kliknięcie rzecz postawioną ręcznie, 6 m przed kamerą albo tam, gdzie wzrok trafia w ziemię), wiersz stanu z plikiem, `*` przy zmianach i ostatnim komunikatem.
- **Land**: ląd poziomu ([assets.md](assets.md), Ląd poziomu). *Terrain*: nazwa świata (to ona daje poziomowi ląd), rozmiar łaty, start gracza, każde ustawienie generatora. *Ground*: warstwy podłoża. *Plants*: reguły roślin i pokrycia. *Water*: wygląd jezior. Woda i rośliny zmieniają się od razu (rośliny po puszczeniu myszy); teren i warstwy podłoża po naciśnięciu **Build**: ląd jest generowany na własnym wątku, a stary nadal widać, potem znika na czas cięcia nowego na łaty. Ustawienia, z których nie da się zrobić lądu, są odrzucane komunikatem. Poziom bez świata ma zamiast tego **Add land**: świat nazwany jak plik poziomu, 1 x 1 km wzgórz z zagłębieniem, trawą i kwiatami, budowany od razu, jako jeden krok do cofnięcia (najpierw zapisz poziom). Miejscem wypieku jest folder `land` projektu albo `--land`; bez obu wypieczony ląd jest tylko czytany, z `--assets`. Encje i rzeczy stawiane ręcznie trafiają tam, gdzie wzrok spotyka grunt.
- Na obrazie: kliknięcie zaznacza to, co jest pod kursorem (prostopadłościan wokół modelu albo kształtu; encje, które same nic nie rysują, to małe niebieskie sześciany, zaznaczona żółta); uchwyt przesuwa (W), obraca (E) albo skaluje (R) zaznaczenie, w osiach świata albo encji (menu Handle). Rzecz postawiona ręcznie przesuwa się po x i z, obraca wokół y i skaluje równo.
- Klawisze: z przytrzymanym nad obrazem prawym przyciskiem myszy mysz rozgląda się, a W/S/A/D latają, E i Q w górę i w dół; środkowy przycisk tylko rozgląda; kółko do przodu i do tyłu; strzałki (albo I/J/K/L, U i O) latają bez przycisku; Shift szybciej. Ctrl+Z cofnij, Ctrl+Y ponów, Ctrl+S zapisz, Ctrl+D powiel, Del usuń.
- Plik: New project, Open project, Cook assets ([project.md](project.md)), New level, Open level, Save, Save as (ścieżka wpisywana; bez systemowego okna wyboru pliku). To, co zgubiłoby niezapisane zmiany, najpierw pyta, zamknięcie okna też. **Play** zapisuje poziom obok edytowanego jako `NAZWA.play.level` i uruchamia grę podaną w `--game` z `--level` tego pliku (i `--land`).
- Poziom zmieniony na dysku przez inny program (agenta, edytor tekstu) jest zauważany w ciągu około sekundy: czytany od razu, gdy tu nic nie jest niezapisane (jeden krok, Ctrl+Z cofa), inaczej edytor pyta: wczytać plik czy zostawić to, co jest tutaj. Zapis na zmieniony plik też pyta. Plik, którego nie da się odczytać, niczego nie zmienia, a wiersz stanu mówi dlaczego.
- Komentarze i puste wiersze pliku zostają przy zapisie: każdy przed wierszem, przed którym stał, odnalezionym po tym, czym ten wiersz jest (`KeepLevelComments`); te od wiersza, którego już nie ma, przechodzą do następnego.
- `--camera X,Y,Z,OBRÓT,POCHYLENIE` ustawia widok (stopnie jak w wolnej kamerze: obrót 0 patrzy wzdłuż -Z, 90 wzdłuż -X); Y zaczęte od + to metry nad gruntem: `editor hunt.poligon --headless --ticks 2 --camera 512,+2,512,90,-5 --dump-frame view.png`.
- Edytor nie uruchamia systemów sceny ani gry: podczas edycji nic nie spada ani nie gra; modele skórowane stoją w pozie spoczynkowej, dzieci na kościach w miejscu kości w tej pozie.
- Gra z własnymi komponentami buduje własny edytor: program, który woła `RunEditor` z `EditorConfig::register_components` (i `level_words` dla wierszy, które czyta sama).

## EditorDocument

```cpp
poligon::EditorDocument document(services, poligon::MakePrefabFolderSource("prefabs"), register_game_components);
document.Open("levels/reserve.level", error);
const flecs::entity crate = document.AddPrefab("props/crate", poligon::Transform({3.0, 0.0, 2.0}), error);
document.SetMember(crate, "Transform.position", "3 0.5 2", error);
document.Undo();
document.Save(error);
```

- Plik: `New`, `Open`, `OpenText`, `Save`, `SaveAs`, `GetText` (cały plik tak, jak by się zapisał, z zachowanymi komentarzami), `IsDirty`, `IsChangedOnDisk`, `Reload` (zmieniony plik, jako jeden krok), `KeepOverDisk`; `Save` odmawia zapisu na plik zmieniony przez inny program, chyba że każe się nadpisać.
- Zaznaczenie: `Select`, `SelectObject`, `ClearSelection`, `Pick(ray)` (najbliższa encja albo rzecz postawiona ręcznie, w którą trafia promień).
- Zmiany, każda jako jeden krok do cofnięcia: `AddEntity`, `AddPrefab`, `DeleteSelection`, `DuplicateSelection` (w tym samym miejscu, pod tym samym rodzicem, z wolną nazwą), `SetMember` (tekst jak w pliku poziomu), `AddComponent`, `RemoveComponent` (nie `Transform`), `Rename` (odmowa, gdy rodzeństwo ma tę nazwę, albo dla spacji, kropki lub dwukropka), `Reparent` (zachowuje miejsce w świecie; odmowa pod samą siebie), `AddObject`, `SetObject`, `SetTransform`, `SetTerrainSetting`, `SetWaterSetting`, `SetWorldSettings`, `SetPlayerStart`, `SetGroundLayers`, `SetPlantRules`. `BeginChange` i `EndChange` robią ze wszystkich zmian między nimi jeden krok: przeciągnięcie suwaka albo uchwytu.
- `Undo`, `Redo`, `CanUndo`, `CanRedo`. Krok trzyma cały poziom jako tekst (i to, co było zaznaczone): cofnięcie czyta ten tekst z powrotem, więc uchwyty encji wzięte przed cofnięciem albo ponowieniem należą do usuniętych encji (trzeba je znaleźć znów po nazwie albo przez zaznaczenie). Proste i dokładne; kosztuje odczyt poziomu na każde cofnięcie (dobre dla setek encji, wolne dla dziesiątek tysięcy).
- `GetWorldTransform`, `UpdateWorldTransforms` (położenia bez uruchamiania systemów), `GetObjectTransform`.

## Sprawdzone

- `editor_test`: poziom otwiera się bez zmian; prefab jest dodany i zaznaczony i zapisany ze swoim prefabem i dwiema zmienionymi składowymi (jedna z nich to własny komponent gry); zła wartość jest odrzucona; dwa cofnięcia dają tekst jak po otwarciu co do bajtu, dwa ponowienia przywracają go razem z zaznaczeniem; dziesięć przesunięć w jednej zmianie cofa się naraz; encja wyjęta na wierzch zostaje w swoim miejscu w świecie (z dokładnością 1e-9 m) i nie da się jej włożyć pod samą siebie; kopia dostaje `flag_2` w tym samym miejscu; usuwanie; promień prosto w dół wybiera flagę nad ziemią, obok niej ziemię, nad głazem głaz; rzecz postawiona ręcznie jest zmieniona i powielona 1 m obok; zapisany poziom wczytany do drugiego dokumentu daje ten sam tekst.
- `editor_runs_headless`: program otwiera poziom przykładu sceny bez okna i go rysuje (`--headless --ticks 2 --dump-frame`).
- `editor_shows_land`: poziom z lądem jest wypiekany i rysowany bez okna. `editor_runs_in_a_window`: z oknem przez kilka sekund (`--show-all`): każde okno i zakładka, uchwyty na encji i na rzeczy postawionej ręcznie oraz ląd budowany na swoim wątku. Powstał, bo krok B został zacommitowany z edytorem, który zatrzymywał się w pierwszej klatce z oknem (ImGuizmo użyte przed początkiem klatki): uruchomienia bez okna pomijają Dear ImGui.
- `example_editor`: dokłada do poziomu przykładu sceny skrzynię i lampę pod nią, przesuwa znak i to cofa, zapisuje.

## Uproszczenia (nazwane)

- Bez systemowego okna wyboru pliku: ścieżki się wpisuje.
- Zaznaczenie nie jest wyróżnione na obrazie poza uchwytem (i żółtym sześcianem encji bez kształtu).
- Ciała nie są pokazane (bez obrysów kształtów kolizji).
- Prefaby stawia się jako egzemplarze; pliku prefabu nie edytuje się w edytorze (to plik tekstowy).
- To, jaki jest rodzaj rośliny (odległości, wiatr, co zatrzymuje gracza), jest w liście assetów, nie w edytorze.
- Bez podglądu ustawień terenu: Build robi cały ląd (mniejszy `size` jest szybszy). Budowania nie da się przerwać; zamknięcie edytora czeka na jego koniec.
- Każdy zbudowany zestaw ustawień generatora zostawia swój plik w `FOLDER_cache` (około 360 MB dla 6 x 6 km); nic ich nie usuwa.
- Komentarz przed encją, której zmieniono nazwę, przechodzi do następnego wiersza (z nazwy to już inna encja), a komentarze przed jednakowymi wierszami (dwie reguły jednego rodzaju) idą według ich kolejności.
- Poziom jest zapisywany z każdym ustawieniem generatora, także tymi, których plik nie wymieniał.
- Bez okna plik nie jest obserwowany.
