# Rules / Правила

1. One pull request does one thing. / Один pull request — одно дело.
2. Say what you tested it on: a real computer (model, `PCI` id) or a virtual machine. "Not tested" is an honest answer too.
   Напишите, на чём проверили: настоящий компьютер (модель, код PCI) или виртуальная машина. «Не проверял» — тоже честный ответ.
3. If you took code from another project, name it and its licence. It must be compatible with GPL v2: MIT, BSD, ISC, GPL v2.
   GPL v3-only and Apache 2.0 code can not be used.
   Чужой код — только с указанием, откуда он, и с подходящей лицензией. GPL v3 и Apache 2.0 не подходят.
4. No closed firmware or drivers inside the repository. / Закрытые прошивки и драйверы в репозиторий не кладём.
5. Every change is read before it is merged. Code that hides what it does is not accepted.
   Каждое изменение читают до приёма. Запутанный код, который скрывает, что делает, не принимаем.
6. Do not publish passwords, Wi-Fi keys, addresses or serial numbers in issues and logs.
   Не выкладывайте пароли, ключи Wi-Fi, адреса и серийные номера.
7. Be polite. / Будьте вежливы.
8. Mistakes are fine. If a driver has typos, small errors or is hard to read, we fix it and make it clear; you stay its author.
   If it has serious errors, we explain them and fix it together with you. After a fix, please test it on your card again.
   Ошибаться можно. Опечатки, мелкие ошибки и непонятный код мы исправим сами, автором останетесь вы.
   Если ошибки серьёзные, объясним их и исправим вместе с вами. После исправления проверьте драйвер на своей карте ещё раз.
9. Say where you learned how the card works: a datasheet, another open driver (with a link) or your own experiments.
   Without this we can not fix serious errors, because we would have to guess. If it is missing, we will ask you.
   Напишите, откуда вы знаете, как устроена карта: документация, другой открытый драйвер (со ссылкой) или свои опыты.
   Без этого серьёзные ошибки не исправить: пришлось бы угадывать. Если этого нет, мы вас спросим.
