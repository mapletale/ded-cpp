#include "help.h"

namespace ded {
namespace {

// clang-format off
constexpr const char* kEnglish =
    R"help(## Dornix Editor (ded)

## Function keys
  F1          this help                 F6 / Shift+F6   next / previous window
  F2, Ctrl+S  save                      F7, Ctrl+F      find
  Shift+F2    save as...                Shift+F7, Ctrl+L  find next
  F3, Ctrl+O  open file                 Alt+F7          find previous
  F4          frame drawing mode        F8, Ctrl+K      delete line
  Ctrl+G      go to line                F9              format paragraph
  F10         menu                      Shift+F9        justify paragraph
  F12         other half of the screen  Ctrl+\          split screen

## Menu
  F10 or Alt+letter: Alt+F File, Alt+E Edit, Alt+S Search, Alt+B Block,
  Alt+O Format, Alt+V View, Alt+W Window, Alt+T Tools, Alt+H Help.
  The highlighted letter works too, in any keyboard layout.

## Moving
  Arrows, Home/End, PgUp/PgDn    - as usual (Home: to indent, then to column 1)
  Ctrl+Left/Right                - by words
  Ctrl+Up/Down                   - by paragraphs
  Ctrl+Home/End, Ctrl+PgUp/PgDn  - start / end of text
  Ctrl+]                         - matching bracket

## Blocks (selection)
  Shift+arrows/Home/End/PgUp/PgDn - normal (stream) block
  Alt+Shift+arrows                - rectangular (column) block
  Alt+C                           - switch block type
  Ctrl+A                          - select all
  Mouse: click, drag, double click selects a word
  Tab / Shift+Tab                 - indent / unindent selected lines

## Editing
  Ctrl+Z / Ctrl+Y          - undo / redo (unlimited within a session)
  Ctrl+C, Ctrl+X, Ctrl+V   - copy, cut, paste
  Ctrl+Ins, Shift+Del, Shift+Ins - the same, old style
  Ctrl+D                   - duplicate line / block
  Alt+Up / Alt+Down        - move line (block of lines)
  Alt+Backspace, Ctrl+Del  - delete word left / right
  Ctrl+E                   - delete to end of line
  Ins                      - insert / overwrite
  Ctrl+T                   - symbol table (box drawing, quotes, etc.)
  Alt+U / Alt+L            - UPPER / lower case (Block menu: Title Case and others)
  Ctrl+B                   - box around the selected rectangle

## Frame drawing (F4)
  Arrows draw a line; crossings are joined automatically.
  Tab - change the pen: single -> double -> eraser.
  Shift+arrows - move without drawing.
  Printable characters - labels (overwrite mode). Esc or F4 - exit.

## Windows
  Ctrl+N - new, Ctrl+W - close, Alt+1...Alt+9 - window by number,
  Alt+0 - list of windows. Ctrl+\ splits the screen, F12 - jump between halves.

## Find and replace
  Match case, whole words, regular expressions
  (\1, \g<name> in the replacement). Replace with confirmation or all at once.

## Encodings
  UTF-8, Windows-1251, KOI8-R, CP866 (DOS), UTF-16 etc. are detected
  automatically. File -> Encoding: reload as another or save as another.
  Line endings (LF / CRLF) are kept as they were.

## Encrypted files
  File -> Encrypt with password. The file is saved encrypted, ded asks for the
  password to open it, F2 saves it encrypted again. The same menu item changes
  or removes the password. CRYPT in the status bar marks such a file.
  A forgotten password cannot be restored by anyone.
  The format is age: "age -d file" opens the file without ded.
  ded --check file...  checks that encrypted files can be read in full.

## Settings
  View -> Language: English, Russian, French. View -> Cursor shape.
  Settings file: ~/.config/ded/config.json

## Tools
  Ctrl+F7                 - check spelling (suggestions, skip, add to dictionary)
                            misspelled words are underlined as you type
  Alt+M / Alt+P           - record / play a keyboard macro
  Ctrl+F2                 - set / remove a bookmark
  Alt+PgDn / Alt+PgUp     - next / previous bookmark
  Alt+Z                   - word wrap on screen (the file is not changed)
  Ctrl+P                  - print;  File -> Export: HTML, RTF, DOCX, PDF
  Tools -> Find in all windows, Bookmark list, Key bindings (keys.json)

## Handy extras
  F5                      - insert date and time. A file that starts with .LOG
                            gets the date and time appended each time it is opened
  Shift+F5                - back to the last edit locations (press again to go further)
  Alt+Ins                 - clipboard history: paste one of the last 20 copies
  Alt+/, Alt+→, Ctrl+Space - complete a word from words in open windows (repeat for next)
  Alt+= or Ctrl+F9        - calculator: "12*3+4 =" before the cursor gets the result;
                            a selected expression is calculated; otherwise a prompt
  Tools -> Add up numbers - sum, average, min, max of the numbers in a block
                            (a column block puts the total under the column)
  Ctrl+F8                 - show invisible characters: · space, → tab, ° no-break
                            space, ¶ line end; status bar shows the character code.
                            Zero-width characters are always shown as ♦
  Format -> Convert styled letters - 𝗯𝗼𝗹𝗱/𝘪𝘵𝘢𝘭𝘪𝘤 letters pasted from chats become
                            ordinary ones (on screen they are always shown plainly)
  Ctrl+F3                 - hex view of the file (F5 offset, F7 text or hex search);
                            binary files offer hex view when opened
  View -> Ruler           - columns, tab stops and the right margin
  AutoCorrect while typing (Format menu, plain text only): -- and " - " become a
  dash, quotes become “curly” or «guillemets» (Russian, French), common typos are
  fixed (teh -> the), a sentence starts with a capital letter. Ctrl+Z right after
  a correction takes it back. Your own list: Format -> AutoCorrect dictionary.
  Open files are restored on the next start. Unsaved text is copied 5 seconds
  after a pause (every 15 while you type) and offered back after a crash; only
  "No, delete" removes the copy. If a file changes on disk, it is reloaded (or you are asked, if you have unsaved changes).

## Long texts
  Ctrl+U                  - show only the lines with a word (or without it). Commands
                            touch only the lines you see: replace, copy, delete, case...
                            Esc or Ctrl+U shows the whole text again
  Alt+-                   - fold the section around the cursor, again to open it (a click
                            on ► works too). Sections are headings in prose and Markdown,
                            indented parts in code. A folded section is moved (Alt+Up/Down),
                            copied and deleted as one line.  Alt+Shift+- folds or opens all
  Shift+F8                - deleted lines and blocks: put one back at the cursor without
                            undoing later edits. Kept until the editor is closed
  Window -> Compare       - two texts side by side, differences in color. Also ded -d A B.
                            Right/Left - next/previous, Tab - side, Enter - edit there
  Calculator (Alt+=)      - click the buttons or type; ( ) ^ sqrt(2) work too. Arrows and
                            Space choose a button, PgUp - earlier sums, Ins - into the text
  File -> Journal of files - what you saved, day by day; Enter opens a file again, typing
                            22.12 or a name filters, Del clears. Off until you switch it
                            on below. Only time and path are kept, on this computer
  Tools -> Switch features on and off: hide what you do not need

## Reading books
  FB2, FB2.ZIP, EPUB, DOCX and ODT files open as books; any text, HTML or
  Markdown file can be read with Shift+F3 (or File -> Read as book, ded -r file).
  Pictures are left out, chapters start on a new page, the place is remembered.
  Right/Left, PgDn/PgUp, Space - turn pages    Tab - contents
  G - go to page or percent    / - find, N - find next    J - justify lines
  + / - page width    1 / 2 / 0 - one page, two-page spread, auto    Esc - close

## Exit
  Alt+X or Ctrl+Q. Unsaved changes are never lost without asking.
)help";

constexpr const char* kRussian =
    R"help(## Dornix Editor (ded)

## Функциональные клавиши
  F1          эта справка               F6 / Shift+F6   след./пред. окно
  F2, Ctrl+S  сохранить                 F7, Ctrl+F      поиск
  Shift+F2    сохранить как...          Shift+F7, Ctrl+L  искать дальше
  F3, Ctrl+O  открыть файл              Alt+F7          искать назад
  F4          режим рисования рамок     F8, Ctrl+K      удалить строку
  Ctrl+G      перейти к строке          F9              форматировать абзац
  F10         меню                      Shift+F9        абзац по ширине
  F12         другая половина экрана    Ctrl+\          разделить экран

## Меню
  F10 или Alt+буква: Alt+Ф Файл, Alt+П Правка, Alt+О Поиск, Alt+Б Блок,
  Alt+Р Формат, Alt+В Вид, Alt+К Окна, Alt+Е Сервис, Alt+С Справка.
  Работает в любой раскладке; английские Alt+F, Alt+E ... тоже работают.

## Перемещение
  Стрелки, Home/End, PgUp/PgDn     - как обычно (Home: к отступу, затем к началу)
  Ctrl+стрелки влево/вправо        - по словам
  Ctrl+стрелки вверх/вниз          - по абзацам
  Ctrl+Home/End, Ctrl+PgUp/PgDn    - начало/конец текста
  Ctrl+]                           - к парной скобке

## Выделение (блоки)
  Shift+стрелки/Home/End/PgUp/PgDn - обычный (потоковый) блок
  Alt+Shift+стрелки                - прямоугольный (колонный) блок
  Alt+C                            - переключить тип блока
  Ctrl+A                           - выделить всё
  Мышь: щелчок, протяжка, двойной щелчок по слову
  Tab / Shift+Tab                  - сдвинуть выделенные строки

## Правка
  Ctrl+Z / Ctrl+Y          - отменить / повторить (без ограничений в сеансе)
  Ctrl+C, Ctrl+X, Ctrl+V   - копировать, вырезать, вставить
  Ctrl+Ins, Shift+Del, Shift+Ins - то же по-старинке
  Ctrl+D                   - дублировать строку / блок
  Alt+вверх / Alt+вниз     - переместить строку (блок строк)
  Alt+Backspace, Ctrl+Del  - удалить слово слева / справа
  Ctrl+E                   - удалить до конца строки
  Ins                      - вставка / замена
  Ctrl+T                   - таблица символов (псевдографика, кавычки, № ...)
  Alt+U / Alt+L            - ВЕРХНИЙ / нижний регистр (другие виды в меню «Блок»)
  Ctrl+B                   - рамка вокруг выделенного прямоугольника

## Рисование рамок (F4)
  Стрелки рисуют линию, пересечения соединяются сами.
  Tab - сменить перо: одинарная -> двойная -> ластик.
  Shift+стрелки - передвинуться, не рисуя.
  Печатные символы - подписи (режим замены). Esc или F4 - выход.

## Окна
  Ctrl+N - новое, Ctrl+W - закрыть, Alt+1...Alt+9 - окно по номеру,
  Alt+0 - список окон. Ctrl+\ делит экран пополам, F12 - переход.

## Поиск и замена
  Поддерживаются регистр, целые слова, регулярные выражения
  (в замене можно \1, \g<имя>). Замена с подтверждением или "все сразу".

## Кодировки
  UTF-8, Windows-1251, KOI8-R, CP866 (DOS), UTF-16 и др. определяются
  автоматически. Файл -> Кодировка: перечитать в другой или сохранить в другой.
  Концы строк (LF / CRLF) сохраняются как были.

## Зашифрованные файлы
  Файл -> Шифрование с паролем. Файл сохраняется зашифрованным, при открытии ded
  спрашивает пароль, F2 снова сохраняет шифр. Там же пароль меняют или снимают.
  Такой файл отмечен словом ШИФР в строке состояния.
  Забытый пароль не восстановит никто.
  Формат - age: команда "age -d файл" откроет файл и без ded.
  ded --check файл...  проверяет, что зашифрованные файлы читаются целиком.

## Настройки
  Вид -> Язык: English, Русский, Français. Вид -> Форма курсора.
  Файл настроек: ~/.config/ded/config.json

## Сервис
  Ctrl+F7                 - проверка орфографии (варианты, пропуск, в словарь)
                            ошибки подчёркиваются прямо при вводе
  Alt+M / Alt+P           - запись / воспроизведение макроса
  Ctrl+F2                 - поставить / снять закладку
  Alt+PgDn / Alt+PgUp     - следующая / предыдущая закладка
  Alt+Z                   - перенос строк по ширине окна (файл не меняется)
  Ctrl+P                  - печать;  Файл -> Экспорт: HTML, RTF, DOCX, PDF
  Сервис -> Найти во всех окнах, Список закладок, Сочетания клавиш (keys.json)

## Полезные мелочи
  F5                      - вставить дату и время. В файл, который начинается
                            с .LOG, дата и время дописываются при каждом открытии
  Shift+F5                - назад к местам последних правок (ещё раз - дальше)
  Alt+Ins                 - журнал буфера обмена: вставить одну из 20 последних копий
  Alt+/, Alt+→, Ctrl+Пробел - дополнить слово словами из открытых окон (повтор - следующее)
  Alt+= или Ctrl+F9       - калькулятор: "12*3+4 =" перед курсором получает ответ;
                            выделенное выражение вычисляется; иначе - окно ввода
  Сервис -> Сложить числа - сумма, среднее, мин. и макс. чисел в блоке
                            (у колонного блока итог встаёт под колонкой)
  Ctrl+F8                 - показать невидимые символы: · пробел, → табуляция,
                            ° неразрывный пробел, ¶ конец строки; в строке
                            состояния код символа. Символы нулевой ширины видны всегда: ♦
  Формат -> Стилизованные буквы - «жирные» буквы из чатов (𝗪𝗵𝗮𝘁) в обычные (на экране
                            они и так показываются обычными, цветом)
  Ctrl+F3                 - шестнадцатеричный просмотр файла (F5 смещение, F7 поиск);
                            двоичные файлы при открытии предлагается смотреть так
  Вид -> Линейка          - колонки, позиции табуляции и правая граница
  Автозамена при вводе (меню Формат, только для обычного текста): -- и " - "
  становятся тире, кавычки - «ёлочками» (или “лапками” в английском тексте),
  частые опечатки исправляются (сдесь -> здесь), предложение начинается с
  заглавной. Ctrl+Z сразу после замены отменяет её. Свой список: Формат ->
  Словарь автозамены.
  Открытые файлы возвращаются при следующем запуске; несохранённый текст
  копируется через 5 секунд после паузы (при наборе - каждые 15) и предлагается
  после сбоя; удаляет копию только ответ «Нет, удалить». Если файл
  изменили снаружи, он перечитывается (или задаётся вопрос, если есть правки).

## Длинные тексты
  Ctrl+U                  - показать только строки со словом (или без него). Команды
                            действуют только на видимые строки: замена, копирование,
                            удаление, регистр... Esc или Ctrl+U возвращает весь текст
  Alt+-                   - свернуть раздел вокруг курсора, ещё раз - развернуть (можно
                            щёлкнуть по ►). Разделы - это заголовки в тексте и Markdown,
                            части с отступом в коде. Свёрнутый раздел переносится
                            (Alt+вверх/вниз), копируется и удаляется как одна строка.
                            Alt+Shift+- сворачивает или разворачивает все
  Shift+F8                - удалённые строки и блоки: вернуть любой к курсору, не отменяя
                            более поздних правок. Хранятся до выхода из редактора
  Окна -> Сравнить        - два текста рядом, отличия цветом. Или ded -d A B.
                            Вправо/Влево - след./пред., Tab - сторона, Enter - править там
  Калькулятор (Alt+=)     - нажимайте кнопки мышью или печатайте; можно ( ) ^ sqrt(2).
                            Стрелки и пробел - выбор кнопки, PgUp - прежние, Ins - в текст
  Файл -> Журнал файлов   - что вы сохраняли по дням; Enter открывает файл снова, набор
                            22.12 или имени отбирает строки, Del очищает. Выключен, пока
                            его не включат (см. ниже). Хранятся только время и путь к
                            файлу, на этом компьютере
  Сервис -> Отключаемые функции: убрать то, что не нужно

## Чтение книг
  FB2, FB2.ZIP, EPUB, DOCX и ODT открываются как книги; любой текст, HTML или
  Markdown можно читать по Shift+F3 (Файл -> Читать как книгу, ded -r файл).
)help"
    R"help(  Картинки пропускаются, главы начинаются с новой страницы, место запоминается.
  Вправо/Влево, PgDn/PgUp, Пробел - листать    Tab - оглавление
  G - страница или процент    / - поиск, N - дальше    J - по ширине
  + / - ширина страницы    1 / 2 / 0 - одна страница, разворот, авто    Esc - закрыть

## Выход
  Alt+X или Ctrl+Q. Несохранённые изменения не потеряются без вопроса.
)help";

constexpr const char* kFrench =
    R"help(## Dornix Editor (ded)

## Touches de fonction
  F1          cette aide                F6 / Maj+F6     fenêtre suivante / préc.
  F2, Ctrl+S  enregistrer               F7, Ctrl+F      rechercher
  Maj+F2      enregistrer sous...       Maj+F7, Ctrl+L  occurrence suivante
  F3, Ctrl+O  ouvrir un fichier         Alt+F7          occurrence précédente
  F4          dessin de cadres          F8, Ctrl+K      supprimer la ligne
  Ctrl+G      aller à la ligne          F9              formater le paragraphe
  F10         menu                      Maj+F9          justifier le paragraphe
  F12         autre moitié de l'écran   Ctrl+\          diviser l'écran

## Menu
  F10 ou Alt+lettre (la lettre en surbrillance), dans toute disposition de clavier.
  Les lettres anglaises fonctionnent aussi : Alt+F, Alt+E, Alt+S, Alt+B,
  Alt+O, Alt+V, Alt+W, Alt+T, Alt+H.

## Déplacement
  Flèches, Début/Fin, PgPréc/PgSuiv - comme d'habitude
  Ctrl+Gauche/Droite               - par mots
  Ctrl+Haut/Bas                    - par paragraphes
  Ctrl+Début/Fin                   - début / fin du texte
  Ctrl+]                           - parenthèse correspondante

## Blocs (sélection)
  Maj+flèches/Début/Fin/PgPréc/PgSuiv - bloc normal
  Alt+Maj+flèches                     - bloc rectangulaire (colonne)
  Alt+C                               - changer le type de bloc
  Ctrl+A                              - tout sélectionner
  Souris : clic, glisser, double-clic sur un mot
  Tab / Maj+Tab                       - décaler les lignes sélectionnées

## Édition
  Ctrl+Z / Ctrl+Y          - annuler / rétablir (sans limite)
  Ctrl+C, Ctrl+X, Ctrl+V   - copier, couper, coller
  Ctrl+Ins, Maj+Suppr, Maj+Ins - la même chose, à l'ancienne
  Ctrl+D                   - dupliquer la ligne / le bloc
  Alt+Haut / Alt+Bas       - déplacer la ligne
  Alt+Retour, Ctrl+Suppr   - supprimer le mot à gauche / à droite
  Ctrl+E                   - supprimer jusqu'à la fin de la ligne
  Ins                      - insertion / remplacement
  Ctrl+T                   - table des symboles
  Alt+U / Alt+L            - MAJUSCULES / minuscules (Initiales : menu Bloc)
  Ctrl+B                   - cadre autour du rectangle sélectionné

## Dessin de cadres (F4)
  Les flèches tracent un trait ; les croisements se raccordent seuls.
  Tab - changer de plume : simple -> double -> gomme.
  Maj+flèches - se déplacer sans tracer.
  Caractères imprimables - légendes. Échap ou F4 - sortir.

## Fenêtres
  Ctrl+N - nouvelle, Ctrl+W - fermer, Alt+1...Alt+9 - fenêtre par numéro,
  Alt+0 - liste. Ctrl+\ divise l'écran, F12 - passer à l'autre moitié.

## Rechercher et remplacer
  Casse, mots entiers, expressions régulières (\1, \g<nom> dans le
  remplacement). Remplacement avec confirmation ou tout d'un coup.

## Codages
  UTF-8, Windows-1251, KOI8-R, CP866 (DOS), UTF-16 etc. sont détectés
  automatiquement. Les fins de ligne (LF / CRLF) sont conservées.

## Fichiers chiffrés
  Fichier -> Chiffrer avec mot de passe. Le fichier est enregistré chiffré, ded
  demande le mot de passe pour l'ouvrir, F2 l'enregistre de nouveau chiffré. La
  même commande change ou retire le mot de passe. CHIFFRÉ dans la barre d'état
  signale un tel fichier. Personne ne peut restaurer un mot de passe oublié.
  Le format est age : "age -d fichier" ouvre le fichier sans ded.
  ded --check fichier...  vérifie que les fichiers chiffrés se lisent en entier.

## Réglages
  Affichage -> Langue : English, Русский, Français. Affichage -> Forme du curseur.
  Fichier de réglages : ~/.config/ded/config.json

## Outils
  Ctrl+F7                 - vérifier l'orthographe (suggestions, ignorer, ajouter)
                            les fautes sont soulignées pendant la saisie
  Alt+M / Alt+P           - enregistrer / jouer une macro clavier
  Ctrl+F2                 - poser / enlever un signet
  Alt+PgSuiv / Alt+PgPréc - signet suivant / précédent
  Alt+Z                   - retour à la ligne à l'écran (le fichier ne change pas)
  Ctrl+P                  - imprimer ;  Fichier -> Exporter : HTML, RTF, DOCX, PDF
  Outils -> Rechercher dans toutes les fenêtres, Signets, Raccourcis (keys.json)

## Petits plus
  F5                      - insérer la date et l'heure. Un fichier qui commence
                            par .LOG reçoit la date et l'heure à chaque ouverture
  Maj+F5                  - revenir aux dernières modifications (encore = plus loin)
  Alt+Inser               - historique du presse-papiers (20 dernières copies)
  Alt+/, Alt+→, Ctrl+Espace - compléter un mot avec les mots des fenêtres ouvertes
  Alt+= ou Ctrl+F9        - calculatrice : "12*3+4 =" avant le curseur reçoit le
                            résultat ; une expression sélectionnée est calculée
  Outils -> Additionner   - somme, moyenne, min, max des nombres du bloc
  Ctrl+F8                 - caractères invisibles : · espace, → tabulation,
                            ° espace insécable, ¶ fin de ligne ; code du caractère
                            dans la barre d'état. Largeur nulle toujours visible : ♦
  Format -> Lettres stylisées - lettres 𝗴𝗿𝗮𝘀𝘀𝗲𝘀 copiées des messageries en lettres
                            normales (à l'écran elles sont déjà affichées normalement)
  Ctrl+F3                 - vue hexadécimale (F5 position, F7 recherche) ; les
                            fichiers binaires la proposent à l'ouverture
  Affichage -> Règle      - colonnes, tabulations et marge droite
  Correction automatique (menu Format, texte brut seulement) : -- devient un
  tiret, les guillemets deviennent « » ou “ ”, les fautes courantes sont
  corrigées, la phrase commence par une majuscule. Ctrl+Z juste après annule
  la correction. Votre liste : Format -> Liste de corrections.
  Les fichiers ouverts sont restaurés au démarrage suivant ; le texte non
  enregistré est copié 5 secondes après une pause (toutes les 15 en tapant) et
  proposé après un plantage ; seul « Non, supprimer » efface la copie.
  Si un fichier change sur le disque, il est rechargé (ou une question est posée).

## Textes longs
  Ctrl+U                  - n'afficher que les lignes avec un mot (ou sans). Les commandes
                            ne touchent que les lignes visibles : remplacer, copier,
                            supprimer... Échap ou Ctrl+U affiche tout le texte
  Alt+-                   - replier la section autour du curseur, encore pour l'ouvrir (ou
                            cliquer sur ►). Titres en prose et Markdown, retraits dans le
                            code. Une section repliée se déplace, se copie et se supprime
                            comme une ligne.  Alt+Maj+- replie ou ouvre tout
  Maj+F8                  - lignes et blocs supprimés : en remettre un au curseur sans
                            annuler la suite. Gardés jusqu'à la fermeture de l'éditeur
  Fenêtres -> Comparer    - deux textes côte à côte, différences en couleur. Ou ded -d A B.
                            Droite/Gauche - suiv./préc., Tab - côté, Entrée - modifier
  Calculatrice (Alt+=)    - cliquer ou taper ; ( ) ^ sqrt(2) aussi. Flèches et Espace -
                            choisir un bouton, PgPréc - calculs passés, Inser - insérer
  Fichier -> Journal      - ce que vous avez enregistré, jour par jour ; Entrée rouvre le
                            fichier, taper 22.12 ou un nom filtre, Suppr efface. Inactif
                            par défaut (voir ci-dessous). Seuls l'heure et le chemin sont
                            gardés, sur cet ordinateur
  Outils -> Choix des fonctions : masquer ce qui ne sert pas

## Lecture de livres
  Les fichiers FB2, FB2.ZIP, EPUB, DOCX et ODT s'ouvrent comme des livres ; tout
  texte, HTML ou Markdown se lit avec Maj+F3 (Fichier -> Lire comme un livre).
  Les images sont omises, chaque chapitre commence une page, la position est retenue.
  Droite/Gauche, PgDn/PgUp, Espace - tourner    Tab - sommaire
  G - page ou pourcentage    / - chercher, N - suivant    J - justifier
  + / - largeur de page    1 / 2 / 0 - une page, deux pages, auto    Échap - fermer

## Quitter
  Alt+X ou Ctrl+Q. Les modifications non enregistrées ne sont jamais perdues sans question.
)help";
// clang-format on

}  // namespace

const char* help_text(std::string_view language) {
    return language == "ru" ? kRussian : language == "fr" ? kFrench : kEnglish;
}

}  // namespace ded
