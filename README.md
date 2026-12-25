# Автоподавач філаменту на дві котушки

Пристрій тримає дві котушки й сам підставляє другу, коли перша закінчилась. Працює лише на автозаміну, без зміни кольорів. Перший принтер: Creality K1, але подавач не залежить від моделі принтера.

![Загальний вигляд](docs/images/overview.png)

## Стан

Це концепція. Фізично ще нічого не зібрано.

| Частина | Стан |
| --- | --- |
| 3D-модель | Готова перша версія, перетинів деталей немає. Ще не друкувалась |
| Прошивка | На два канали, працює і з одним екструдером. Збирається, логіка проходить симуляцію, на платі не запускалась |
| Заміна A → B і назад, сигнал до принтера | Є в прошивці, перевірено лише симуляцією |

Перед використанням конструкцію та електрику має перевірити людина, яка на цьому знається.

## Прошивка

Прошивка збирається на [pioarduino](https://github.com/pioarduino/platform-espressif32): це платформа ESP32 для PlatformIO зі свіжим ядром Arduino. Версії зафіксовано в `platformio.ini`, усе потрібне завантажиться саме.

Для зручної роботи у VS Code радимо розширення **[pioarduino IDE](https://marketplace.visualstudio.com/items?itemName=pioarduino.pioarduino-ide)** і **[C/C++](https://marketplace.visualstudio.com/items?itemName=ms-vscode.cpptools)** від Microsoft. Відкрийте теку репозиторію, під'єднайте плату через Type-C і натисніть **Upload** внизу вікна. Розширення PlatformIO IDE поруч не тримайте: вони заважають одне одному.

Докладно: [прошивання](firmware/feeder_bench/README.md#прошивання) і [перевірка голої плати](firmware/feeder_bench/README.md#гола-плата).

## Що де лежить

| Шлях | Що там |
| --- | --- |
| [docs/concept.md](docs/concept.md) | Як це працює, перелік деталей, план прототипу, ризики |
| [docs/k1-extruder.md](docs/k1-extruder.md) | Екструдер K1 як привід: що купити й що виміряти |
| [docs/pinout.md](docs/pinout.md) | Виводи ESP32-S3 SuperMini і підключення |
| [docs/wiring.svg](docs/wiring.svg) | Повна схема підключень |
| [docs/build-plan.md](docs/build-plan.md) | Від закупівлі до запуску, чернетка |
| [docs/swap-logic.md](docs/swap-logic.md) | Алгоритм переходу з котушки A на B, завдання для прошивки |
| [docs/decisions.md](docs/decisions.md) | Що й чому вирішено, відкриті питання |
| [firmware/feeder_bench](firmware/feeder_bench/README.md) | Прошивка, підключення й перший запуск. Збирається на pioarduino, проєкт у `platformio.ini` |
| [firmware/test](firmware/test) | Перевірка логіки на комп'ютері |
| [model](model/README.md) | Вихідні файли 3D-моделі, STL і STEP |
| [CLAUDE.md](CLAUDE.md) | Контекст для Claude Code |

3D-модель у браузері: https://claude.ai/artifact/6FpDCpRRixwfpkPddXK6qn

## З чого почати

1. Надрукувати дві половини Y-з'єднувача й каретку, проштовхнути нитку рукою. Потрібно 20 переходів A → B поспіль без зачеплення.
2. Зібрати стенд з одним екструдером K1 за [інструкцією](firmware/feeder_bench/README.md).
