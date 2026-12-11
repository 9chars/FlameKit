FlameKit's game-style menus (the Juke Box menu) are drawn with these fonts. They are loaded by FlameKit Native for
the game only (AddFontResourceEx, private): nothing is installed in Windows.

FK-Cinzel.ttf          Cinzel (weight 500)            SIL Open Font License 1.1, OFL_Cinzel.txt
FK-Alegreya.ttf        Alegreya (weight 500)          SIL Open Font License 1.1, OFL_Alegreya.txt
FK-Alegreya-Italic.ttf Alegreya Italic (weight 400)   SIL Open Font License 1.1, OFL_Alegreya.txt
FK-AlegreyaSans.ttf    Alegreya Sans Medium           SIL Open Font License 1.1, OFL_AlegreyaSans.txt

Modified versions: static instances of the variable fonts from github.com/google/fonts, renamed with "FK " so each
style has a family name of its own (tools: fontTools varLib.instancer). The fonts themselves are unchanged otherwise.
