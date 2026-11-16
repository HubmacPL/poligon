# Animacja szkieletowa

Jak model się wygina: szkielet ze stawów, siatka, której wierzchołki za nimi podążają, i klipy mówiące, jak stawy ruszają się w czasie.

Nagłówki: `poligon/animation/animation.h`, `poligon/animation/animation_build.h` (strona narzędzi), `poligon/assets/model.h`, `poligon/render/renderer.h`. Przykład: `examples/animation/animation`. Test: `tests/animation/skinning_render_test.cpp`.

## Pojęcia

- **Staw** (kość, ang. joint): punkt szkieletu z położeniem względem stawu nadrzędnego. Ruch stawu porusza wszystkie stawy pod nim.
- **Skinning**: każdy wierzchołek siatki podąża za najwyżej czterema stawami, za każdym z pewną wagą; wagi sumują się do 1. Gdy stawy się ruszają, wierzchołek trafia w ważoną mieszankę miejsc, w które zaniósłby go każdy ze stawów.
- **Poza spoczynkowa** (rest pose): gdzie są stawy, gdy nie gra żadna animacja. **Poza wiązania** (bind pose): gdzie były, gdy przypinano do nich siatkę. Macierz `inverse_bind` stawu przenosi wierzchołek z siatki do przestrzeni tego stawu w pozie wiązania.
- **Poza**: jeden `JointTransform` (przesunięcie, obrót, skala względem rodzica) na staw.
- **Macierze stawów**: jedna macierz na staw, przenosząca wierzchołek z miejsca, w którym go wymodelowano, tam, gdzie stawia go staw w pozie. Tego potrzebuje karta graficzna.

## Dane

- `Skeleton` to lista stawów (`Joint`); rodzic zawsze stoi przed dziećmi. `Skeleton::FindJoint(name)` znajduje staw po nazwie.
- `AnimationClip` ma nazwę, czas trwania w sekundach i po jednym `AnimationChannel` na ruszający się staw, każdy z osobnymi listami kluczy przesunięcia, obrotu i skali (czas w sekundach, wartość).
- `LoadModelFromFile` wypełnia `Model::skeleton` i `Model::animations`, gdy plik ma siatkę ze skinningiem. Stawy to kości z pliku, za którymi podąża jakiś wierzchołek (waga powyżej 0), plus każdy węzeł nad nimi w drzewie pliku. Staw skóry, za którym nie podąża żaden wierzchołek, jest pomijany, cokolwiek plik wymienia: import glTF w Assimpie daje takiemu stawowi wagę 0 na pierwszym wierzchołku siatki i część takich stawów trafiała dotąd do szkieletu, więc poziomy jednego modelu z tym samym szkieletem i wagami miały różne stawy (pełny model odrzucał wtedy swój prostszy poziom). Prostszy poziom jest ustawiany stawami pełnego modelu, dopasowanymi po nazwach, więc jego stawy muszą być w szkielecie pełnego modelu: przy gotowaniu cooker czyta najpierw prostsze poziomy i robi szkielet pełnego modelu ze stawów, za którymi podąża jego własna siatka, i tych, za którymi podąża którykolwiek z jego poziomów (`ModelImportOptions::extra_joints`; staw, za którym podąża tylko prostszy poziom, bierze pozę wiązania z tego poziomu). Taki staw musi być węzłem w pliku pełnego modelu (eksportery glTF zapisują cały szkielet w skórze każdego poziomu), inaczej cooker to zgłasza. Poziom, który podąża za mniejszą liczbą stawów, jest w porządku. `ModelMesh::skin` trzyma po jednym `SkinVertex` (cztery numery stawów, cztery wagi) na wierzchołek; dla sztywnej siatki jest pusty.
- Ograniczenia: 256 stawów na szkielet (model z większą liczbą wczytuje się bez szkieletu, z ostrzeżeniem), cztery stawy na wierzchołek (zostają cztery najsilniejsze). Animacje części sztywnych (drzwi, koło) nie są wczytywane.
- `model_viewer PLIK --headless` wypisuje liczbę stawów i klipy z czasami trwania.

## Odtwarzanie klipów

```cpp
const poligon::AnimationSet& animations = *loaded_model->animations;  // model wypieczony; albo BuildAnimationSet
poligon::AnimationPlayer player(animations);                          // jeden na postać
player.Play(animations.FindClip("Walk"));
player.Update(tick.delta_seconds);                                    // co tick
poligon::DrawModel(renderer, render_model, transform, player.GetJointMatrices());   // co klatkę
```

- `AnimationSet` przygotowuje szkielet i jego klipy do odtwarzania; buduje się go raz na model i współdzieli. `AnimationPlayer` trzyma czas jednej postaci. Zestaw musi żyć dłużej niż jego odtwarzacze.
- Wypieczony model (poligon/assets/assets.h) przynosi zestaw gotowy: `LoadedModel::animations`, wczytany z archiwum ozz-animation zapisanego przez wypiekacz, bez budowania. `AnimationSet::SaveArchive()` daje to archiwum (własny format ozz dla zbudowanych szkieletów i klipów), a `AnimationSet::LoadArchive(szkielet, bajty, błąd)` wczytuje je z powrotem dla szkieletu, z którego powstało; wczytany zestaw gra dokładnie tak jak zapisany (`tests/animation/animation_archive_test.cpp`). Budowanie z klipów, `BuildAnimationSet(szkielet, klipy)` w `poligon/animation/animation_build.h`, służy modelom czytanym prosto z plików (wypiekacz, przeglądarka, przykłady). Leży we własnej bibliotece, `poligon_animation_build`, razem z częścią ozz do budowania; gra wczytująca modele wypieczone linkuje tylko `poligon_animation` (gra toy tak robi, zob. building.md).
- `Play(clip, fade_seconds, loop)` zaczyna klip od początku. To, co grało, wygasa przez `fade_seconds`, a nowy klip w tym czasie narasta, więc chód przechodzi w bieg bez szarpnięcia. Klip zapętlony zaczyna się od nowa po końcu; niezapętlony zatrzymuje się na ostatniej chwili (`IsFinished()`).
- `SetSpeed(2.0f)` gra dwa razy szybciej; `GetClip()`, `GetTime()` mówią, gdzie jest odtwarzacz.
- Czas rusza się tylko w `Update`, o podaną wartość. Przy stałym ticku odtwarzanie jest przez to powtarzalne: te same kroki dają macierze stawów identyczne co do bitu (sprawdzane testem).
- Pracę wykonuje biblioteka ozz-animation (MIT); nic z niej nie wystaje poza `animation.cpp`. Klipy są przechowywane skompresowane, więc poza wraca z błędem ułamka milimetra na metr. Między dwoma kluczami obroty są mieszane po prostej i normalizowane, co wystarcza przy kluczach tak gęstych, jak w plikach animacji.
- Klip, który nie wymienia stawu albo jednej z jego trzech części, zostawia tę część w pozie spoczynkowej.
- Przeglądarka: `model_viewer PLIK OBRÓT POCHYLENIE ODLEGŁOŚĆ KLIP` gra wskazany klip; C przełącza na następny. Z `--headless --ticks N` obraz powstaje N sześćdziesiątych sekundy od początku klipu.
- `forest_scene` ma na polanie cztery lisy (dwa krążące, jeden stojący, jeden wyjący). Używa realistycznego lisa z `poligon-assets/source/sketchfab/fox_realistic_demo` (FBX, 103 stawy), jeśli tam jest, a w przeciwnym razie próbki Khronosa z `poligon-assets/source/khronos/fox`.

## Od pozy do obrazu

Bez odtwarzacza pozę można ustawić ręcznie:

```cpp
std::vector<poligon::JointTransform> pose = poligon::GetRestPose(model.skeleton);
pose[joint].rotation = ...;                       // albo, później, poza próbkowana z klipu
const std::vector<glm::mat4> matrices = poligon::ComputeJointMatrices(model.skeleton, pose);
poligon::DrawModel(renderer, render_model, transform, matrices);
```

- `DrawModel(renderer, render_model, transform)` bez macierzy rysuje model ze skinningiem w pozie spoczynkowej.
- Ostatni argument `object_id` (dowolna niezerowa liczba stała dla zwierzęcia) pozwala czasowemu wygładzaniu krawędzi śledzić ruch i pozę modelu (wektory ruchu, zob. [rendering.md](rendering.md)).
- Pod `DrawModel`: `Renderer::CreateSkinnedMesh(vertices, skin, ...)` i `Renderer::DrawSkinnedMesh(mesh, transform, material, joint_matrices, joint_count)`. Macierze są kopiowane w chwili wywołania.
- Siatkę ze skinningiem ustawiają jej stawy i `transform`; węzeł, na którym wisi w pliku, jest pomijany, jak nakazuje glTF.

## W rendererze

- Siatka ze skinningiem ma drugi bufor wierzchołków ze stawami i wagami i rysuje ją `mesh_skinned.vert.hlsl`, tak samo w przebiegu sceny, głębi i cieni, więc cienie, przyciemnianie zagłębień i mgła podążają za pozą. Shadery fragmentów są te same co dla siatek sztywnych.
- Macierze stawów wszystkich takich siatek z klatki trafiają do jednego bufora na karcie, wysyłanego raz w `EndFrame`; każde rysowanie podaje tylko, gdzie zaczynają się jego macierze.
- Shader czyta ten bufor jako zwykłe bajty (`ByteAddressBuffer`). Przy `StructuredBuffer` Direct3D 12 przez SDL GPU po cichu czyta zera i siatka znika, bez żadnego komunikatu warstwy diagnostycznej.
- Odrzucanie używa pudełka, które obejmuje siatkę w bieżącej pozie: własne pudełko siatki przeniesione przez każdy staw.

## Ruch korzenia

Klipy często niosą ruch zwierzęcia po ziemi: chód przesuwa je o 0,78 m na pętlę, skręt je obraca. Grane w miejscu z prędkością ustawioną ręcznie ślizgają nogami. Z ruchem korzenia postać przesuwa ruch samego klipu.

```cpp
poligon::RootMotionSettings root_motion;
root_motion.joint = "root";                      // staw, który w klipach idzie razem z postacią
auto set = poligon::BuildAnimationSet(skeleton, clips, &root_motion);   // albo "root_motion root" w liście assetów
// co tik:
const poligon::RootMotion motion = player.Update(tick.delta_seconds);
position += rotation * motion.translation;
rotation = rotation * motion.rotation;
```

- `BuildAnimationSet(skeleton, clips, &settings)` wyjmuje ruch wskazanego stawu z każdego klipu `MotionExtractor`em z ozz-animation: jego kroki wzdłuż x i z, z `vertical` także wzdłuż y, a z `turn` (domyślnie włączone) jego obroty wokół y, liczone od pierwszej chwili klipu. Klip gra potem w miejscu (staw zostaje tam, gdzie był na początku), a ruch jest trzymany obok jako dwie ścieżki (`Float3Track` i `QuaternionTrack` z ozz). Staw może być korzeniem albo leżeć pod korzeniami, które się nie ruszają; ruch jest znajdowany w przestrzeni jego rodzica (której y musi wskazywać w górę) i oddawany w przestrzeni modelu, obrócony i przeskalowany spoczynkowym położeniem rodzica.
- Klip może zamiast tego przynieść ruch korzenia jako klucze (`AnimationClip::root_motion`: czasy, przesunięcia, obroty w przestrzeni modelu), dla narzędzia, które ma go osobno od stawów; taki klip zostawia stawy, jakie są.
- `AnimationPlayer::Update` zwraca, jak klipy przesunęły postać w tym kroku (`RootMotion`: przesunięcie i obrót od miejsca i kierunku, w którym postać stała): przez koniec zapętlonego klipu cały ruch klipu jeszcze raz za każdy miniony koniec; gdy jeden klip przechodzi w drugi, oba ruchy mieszane ich wagami (`MotionBlendingJob` z ozz), więc chód przechodzący w stanie zwalnia do zatrzymania. Klipy bez ruchu korzenia dają przekształcenie tożsamościowe. `AnimationSet::HasRootMotion(clip)` i `GetClipRootMotion(clip)` (ruch od początku do końca klipu) mówią, co klip niesie.
- Ugotowane archiwum trzyma ścieżki za klipami; archiwa bez nich dalej się wczytują. W liście assetów: `root_motion STAW` (reszta linii, ze spacjami), `root_motion_vertical 1`, `root_motion_turn 0` ([assets.md](assets.md)).
- Przykład `examples/animation/root_motion`; test `tests/animation/root_motion_test.cpp` (6 m z 3 s chodu po 2 m przez jego końce, cztery ćwierćobroty zamykające kwadrat, przejście zwalniające do zatrzymania, obrócony i przeskalowany armature, archiwum, klucze podane w kodzie).

## Stan odtwarzacza

`AnimationPlayer::GetState()` oddaje wszystko, co odtwarzacz pamięta, jako zwykłe wartości (`AnimationPlayerState`: klip, jego czas, prędkość i zapętlenie, klip zanikający z tym samym, długość i postęp przejścia), a `SetState(state)` to przywraca: odtwarzacz z cudzym stanem gra dalej dokładnie jak tamten, poza i ruch korzenia. Gra trzyma go w komponencie ECS, żeby zrzut i hash stanu obejmowały to, co robią jej zwierzęta. Biblioteka animacji nie zna flecs, więc gra sama rejestruje pola:

```cpp
world.component<poligon::AnimationPlayerState>()
    .member<int>("clip").member<float>("time").member<float>("speed").member<bool>("loop")
    .member<int>("fading_clip").member<float>("fading_time").member<float>("fading_speed").member<bool>("fading_loop")
    .member<float>("fade_seconds").member<float>("fade_elapsed");
// po Update:  entity.set<poligon::AnimationPlayerState>(player.GetState());
// po wczytaniu stanu:  player.SetState(entity.get<poligon::AnimationPlayerState>());
```

## Warstwy

Postać może grać kilka klipów naraz, każdy na swojej części ciała (luka 47 portu: nogi idą, a góra ciała celuje albo przeładowuje):

```cpp
poligon::AnimationPlayer player(animations);
const int upper = player.AddLayer(poligon::AnimationLayerBlend::Override,
                                  poligon::MakeJointMask(skeleton, skeleton.FindJoint("Spine")));
const int recoil = player.AddLayer(poligon::AnimationLayerBlend::Additive);
player.Play(walk);                                  // warstwa 0: całe ciało
player.PlayOnLayer(upper, aim);                     // kręgosłup i wszystko pod nim
player.PlayOnLayer(recoil, kick, 0.0f, false);      // dodany na wierzch przy strzale
player.PlayOnLayer(upper, reload, 0.2f);            // góra ciała się zmienia, nogi idą dalej
```

- Warstwa 0 to to, co zawsze grało `Play`. `AddLayer(blend, joint_weights)` dodaje warstwy nad nią (najwyżej `kMaxAnimationLayers` = 8 razem z warstwą 0); każda ma własny klip, czas, prędkość, przejście, wagę (`SetLayerWeight`, 0 do 1) i wagę na kość (`SetLayerJointWeights`; pusta = każda kość). `MakeJointMask(skeleton, joint, weight)` daje kość i wszystko pod nią.
- Warstwy `Override` są mieszane od góry: na każdej kości warstwa bierze swoją wagę razy swoją wagę kości z tego, co pokazałyby warstwy pod nią, a warstwa 0 (albo poza spoczynkowa, gdzie nic nie gra) resztę. Warstwa z maską od kręgosłupa w górę zastępuje więc górę ciała i zostawia nogi dokładnie takie, jak ma je warstwa 0; przy wadze 0,5 góra ciała jest w pół drogi. Klip zagrany na warstwie, która nic nie grała, narasta nad pozą pod spodem; `StopLayer(layer, fade)` go wygasza.
- Warstwy `Additive` dodają do zmieszanej pozy ruch swojego klipu od jego pierwszej chwili, razy swoje wagi (tak jak robi takie klipy budowniczy addytywny ozz-animation: obrót `conj(first) * now`, przesunięcie `now - first`, skala `now / first`; różnica jest liczona w trakcie grania, więc każdy klip zestawu da się zagrać jako dodawany). Odrzut albo oddech zrobiony jako zwykły klip zaczynający się w spoczynku działa bez zmian.
- Ruch korzenia pochodzi tylko z warstwy 0.
- Mieszanie przez `BlendingJob` z ozz-animation z wagami na kość i warstwami dodawanymi. Gdy żadna warstwa nie gra, odtwarzacz idzie dawną drogą, więc odtwarzacz z samą warstwą 0 daje te same macierze co przed warstwami.
- Stan: `GetLayersState()` i `SetLayersState(state)` dają i przyjmują warstwy nad 0 jako wartości (`AnimationLayersState`: `count` i tablica `AnimationLayerState`, która ma pola `AnimationPlayerState` i wagę warstwy), obok `GetState()` dla warstwy 0. Same warstwy (ile, zastępujące czy dodawane, wagi kości) są ustawieniem odtwarzacza, robionym przed ustawieniem stanu. Rejestracja we flecs jak w `tests/animation/animation_layers_test.cpp`: pola `AnimationLayerState`, potem `.member<poligon::AnimationLayerState>("layers", poligon::kMaxAnimationLayers - 1)`.
- Test: `tests/animation/animation_layers_test.cpp` (szkielet z nogą oraz kręgosłupem z ręką pod miednicą: chód na dole i machanie na górze ułożone jak każdy klip w 0,5 s z dokładnością 0,002; przejście w górnej warstwie zostawia nogę i miednicę co do bitu; dodawany odrzut przy 0,5 daje połowę pchnięcia, 0,1000 z 0,2, i połowę obrotu, 9,99 z 20 stopni; warstwa w połowie narastania jest w połowie; po wygaszeniu poza warstwy 0; dwa odtwarzacze i świeży z obydwoma stanami zgadzają się co do bitu; stan warstw w hashu stanu). Przykład: `examples/animation/animation_layers`.

## Kości bez wierzchołków (kamera, punkty przypięcia)

Szkielet zostawia tylko kości, za którymi idzie jakiś wierzchołek, i węzły nad nimi (żeby poziomy jednego modelu się zgadzały), co wyrzuca kości potrzebne grze, choć nic do nich nie jest przypięte: miejsce kamery pierwszej osoby przy głowie, punkt, na którym wisi broń przy dłoni, które klipy gry ruszają (luka 53 portu). Lista assetów je zostawia:

```
model hands/hunter
source hunter_arms.gltf
keep_joint CameraPosition
keep_joint AttachHandLeft
keep_joint AttachHandRight
```

- `keep_joint NAZWA` (po jednej w wierszu) zostawia ten węzeł pliku w szkielecie, z węzłami nad nim i z tym, co robią z nim klipy. Nazwa, której węzła plik nie ma, zatrzymuje gotowanie z `keep_joint NAZWA: PLIK has no node of that name`. `keep_joint *` zostawia każdy węzeł, który skóra wymienia jako kość (z wagami albo bez), i każdy węzeł, który rusza klip. Z kodu: `ModelImportOptions::extra_joints` i `keep_all_joints`. Bez tych wierszy szkielet jest jak dotąd.
- `AnimationPlayer::GetJointModelMatrices()` daje, gdzie jest każda kość w bieżącej chwili w przestrzeni modelu (macierz kości bez odwrotnej macierzy bind), bez względu na to, jaką pozę bind plik dał kości bez wierzchołków: broń rysuje się w `położenie modelu * GetJointModelMatrices()[grip]`, kamerę stawia w `położenie modelu * GetJointModelMatrices()[camera]`.
- Test: w `tests/assets/assets_test.cpp` skórowane ramię z „eye” (w skórze, bez wag) i „grip” (pod ramieniem, poza skórą), obie przesuwane przez klip o 0,3 m: bez `keep_joint` żadnej nie ma w ugotowanym szkielecie; z nazwami albo z `*` są obie; w połowie klipu „eye” jest w (0,15; 0,5; 0), a „grip” w (−0,247; 1,460; 0) na ramieniu obróconym przez klip o 45 stopni; błędna nazwa to błąd, który ją wymienia. Przykład: `examples/animation/animation_layers` śledzi dłoń przez `GetJointModelMatrices`.

## Znane ograniczenia

- Normalne siatki ze skinningiem są poprawne dla stawów, które się obracają i skalują równomiernie; nierównomierna skala stawu wymagałaby dodatkowej matematyki.
- Pudełko do odrzucania jest bezpieczne, ale hojne dla modeli, których stawy leżą daleko od siebie.
- Przejście miesza dwa klipy; przełączanie klipów szybciej, niż trwa przejście, porzuca najstarszy z małym przeskokiem.
- Jeszcze nieużywane z ozz: stawianie nóg na nierównym terenie (IK dwóch kości).
- Zwierzęta w `forest_scene` lekko się ślizgają: ich prędkość po ziemi jest ustawiona ręcznie, bo klipy lisa nie niosą własnego ruchu (zrobiono je w miejscu).
