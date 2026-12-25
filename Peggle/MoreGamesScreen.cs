using System;
using Microsoft.Xna.Framework;
using static Sexy.Layout;

namespace Sexy
{
    /// <summary>
    /// The More Games screen (Sexy::MoreGamesScreen, id 44): a full-screen ThunderDialog with Warren,
    /// a blurb and a scrolling list of game banners read from net_content/more_games.xml,
    /// plus a BACK button.
    /// </summary>
    public class MoreGamesScreen : ThunderDialog, INavHandler
    {
        public ThunderballApp mApp;                               // 0x128

        public ThunderButton mBackButton;                         // 0x12c

        public MoreGamesListWidget mListWidget;                   // 0x130

        public ThunderScrollWidget mScrollWidget;                 // 0x134

        public string mLexText = "";                              // 0x138
#if MIYOO
        private TRect mPanelRect;
#endif

        // 0019888c
        public MoreGamesScreen(ThunderballApp theApp)
#if MIYOO
            : base(DialogId.DIALOG_CREDITS, true, GetMiyooControlsTitle(), "", "", 0)
#else
            : base(DialogId.DIALOG_CREDITS, true, SexyAppBase.Loc("More Games!"), "", "", 0)
#endif
        {
            mApp = theApp;
#if MIYOO
            if (Res.IMAGE_WAREN_LARGE == null)
            {
                mApp.LoadMainMenuResources();
            }
#else
            mListWidget = new MoreGamesListWidget(theApp);
            mScrollWidget = new ThunderScrollWidget();
            AddWidget(mScrollWidget);
            mScrollWidget.AddWidget(mListWidget);
#endif
            Image orange = Res.IMAGE_BUTTON_ORANGE;
            int w = orange.mWidth;
            int h = orange.mHeight;
            mBackButton = new ThunderButton(orange, 0, this);
            mBackButton.mOverlayText = SexyAppBase.Loc("BACK"); // 0x138
            mBackButton.mButtonImage = orange;                  // 0x88
            mBackButton.mComponentImage = orange;               // 0xf8
            mBackButton.mWidth = w;
            mBackButton.mHeight = h / 2;
            mBackButton.mNormalRect = new TRect(0, 0, w, h / 2);
            mBackButton.mOverRect = new TRect(0, 0, w, h / 2);
            mBackButton.mDownRect = new TRect(0, h / 2, w, h / 2);
            AddWidget(mBackButton);
#if MIYOO
            mLexText = "";
#else
            LoadGames();
#endif
        }

#if MIYOO
        private static string LangCode() => (ContentFS.Language ?? "en").ToLowerInvariant();

        public static void GetMiyooSignLabels(out string title, out string sub)
        {
            switch (LangCode())
            {
                case "es": title = "CONTROLES"; sub = "PULSA A"; break;
                case "fr": title = "COMMANDES"; sub = "APPUYEZ A"; break;
                case "de": title = "STEUERUNG"; sub = "DRÜCKE A"; break;
                case "it": title = "COMANDI";   sub = "PREMI A"; break;
                default:   title = "CONTROLS";  sub = "PRESS A"; break;
            }
        }

        private static string GetMiyooControlsTitle()
        {
            switch (LangCode())
            {
                case "es": return "Controles";
                case "fr": return "Commandes";
                case "de": return "Steuerung";
                case "it": return "Comandi";
                default:   return "Controls";
            }
        }

        private static string GetMiyooControlsIntro()
        {
            switch (LangCode())
            {
                case "es": return "Controles de Miyoo para Peggle:";
                case "fr": return "Commandes Miyoo pour Peggle :";
                case "de": return "Miyoo-Steuerung für Peggle:";
                case "it": return "Comandi Miyoo per Peggle:";
                default:   return "Miyoo Controls for Peggle:";
            }
        }

        private sealed class MiyooControlRow
        {
            public readonly string Key;
            public readonly string Desc;
            public MiyooControlRow(string key, string desc) { Key = key; Desc = desc; }
        }

        private sealed class MiyooControlsPage
        {
            public readonly string InGameHdr;
            public readonly MiyooControlRow[] InGame;
            public readonly string MenusHdr;
            public readonly MiyooControlRow[] Menus;
            public MiyooControlsPage(string inGameHdr, MiyooControlRow[] inGame, string menusHdr, MiyooControlRow[] menus)
            {
                InGameHdr = inGameHdr; InGame = inGame; MenusHdr = menusHdr; Menus = menus;
            }
        }

        private static MiyooControlsPage GetMiyooControlRows()
        {
            switch (LangCode())
            {
                case "es":
                    return new MiyooControlsPage(
                        "EN PARTIDA",
                        new[]
                        {
                            new MiyooControlRow("D-PAD", "Apuntar cañón"),
                            new MiyooControlRow("L2 / R2 + D-PAD", "Apuntado lento de precisión"),
                            new MiyooControlRow("L1 / R1", "Micro-ajuste paso a paso"),
                            new MiyooControlRow("A", "Disparar / Flippers de Claude"),
                            new MiyooControlRow("X (mantener)", "Fast-Forward"),
                            new MiyooControlRow("Y", "Acercar / Alejar Zoom"),
                            new MiyooControlRow("START / B", "Menú de Pausa / Opciones"),
                            new MiyooControlRow("MENU", "Guardar nivel y salir")
                        },
                        "MENÚS Y SISTEMA",
                        new[]
                        {
                            new MiyooControlRow("D-PAD", "Mover selección"),
                            new MiyooControlRow("A / B", "Aceptar / Volver"),
                            new MiyooControlRow("L1 / R1", "Cambiar página"),
                            new MiyooControlRow("MENU", "Salir a OnionOS")
                        }
                    );
                case "fr":
                    return new MiyooControlsPage(
                        "EN JEU",
                        new[]
                        {
                            new MiyooControlRow("D-PAD", "Viser avec le canon"),
                            new MiyooControlRow("L2 / R2 + D-PAD", "Visée lente de précision"),
                            new MiyooControlRow("L1 / R1", "Micro-ajustement pas à pas"),
                            new MiyooControlRow("A", "Tirer / Flippers de Claude"),
                            new MiyooControlRow("X (maintenir)", "Avance rapide"),
                            new MiyooControlRow("Y", "Activer / Couper le Zoom"),
                            new MiyooControlRow("START / B", "Pause / Options"),
                            new MiyooControlRow("MENU", "Sauvegarder et quitter")
                        },
                        "MENUS ET SYSTÈME",
                        new[]
                        {
                            new MiyooControlRow("D-PAD", "Naviguer dans les menus"),
                            new MiyooControlRow("A / B", "Confirmer / Retour"),
                            new MiyooControlRow("L1 / R1", "Changer de page"),
                            new MiyooControlRow("MENU", "Quitter vers OnionOS")
                        }
                    );
                case "de":
                    return new MiyooControlsPage(
                        "IM SPIEL",
                        new[]
                        {
                            new MiyooControlRow("STEUERKREUZ", "Kanone zielen"),
                            new MiyooControlRow("L2 / R2 + KREUZ", "Langsames Präzisionszielen"),
                            new MiyooControlRow("L1 / R1", "Feinjustierung (1 Schritt)"),
                            new MiyooControlRow("A", "Schießen / Claudes Flipper"),
                            new MiyooControlRow("X (halten)", "Vorspulen"),
                            new MiyooControlRow("Y", "Zoom ein / aus"),
                            new MiyooControlRow("START / B", "Pause / Optionen"),
                            new MiyooControlRow("MENU", "Level speichern & beenden")
                        },
                        "MENÜS & SYSTEM",
                        new[]
                        {
                            new MiyooControlRow("STEUERKREUZ", "Auswahl bewegen"),
                            new MiyooControlRow("A / B", "Bestätigen / Zurück"),
                            new MiyooControlRow("L1 / R1", "Seite wechseln"),
                            new MiyooControlRow("MENU", "Beenden (OnionOS)")
                        }
                    );
                case "it":
                    return new MiyooControlsPage(
                        "IN PARTITA",
                        new[]
                        {
                            new MiyooControlRow("D-PAD", "Mira il cannone"),
                            new MiyooControlRow("L2 / R2 + D-PAD", "Mira lenta di precisione"),
                            new MiyooControlRow("L1 / R1", "Micro-regolazione (1 passo)"),
                            new MiyooControlRow("A", "Spara / Flipper di Claude"),
                            new MiyooControlRow("X (tieni)", "Avanzamento rapido"),
                            new MiyooControlRow("Y", "Attiva / Disattiva Zoom"),
                            new MiyooControlRow("START / B", "Pausa / Opzioni"),
                            new MiyooControlRow("MENU", "Salva livello ed esci")
                        },
                        "MENU E SISTEMA",
                        new[]
                        {
                            new MiyooControlRow("D-PAD", "Muovi selezione"),
                            new MiyooControlRow("A / B", "Conferma / Indietro"),
                            new MiyooControlRow("L1 / R1", "Cambia pagina"),
                            new MiyooControlRow("MENU", "Esci a OnionOS")
                        }
                    );
                default:
                    return new MiyooControlsPage(
                        "IN-GAME",
                        new[]
                        {
                            new MiyooControlRow("D-PAD", "Aim cannon"),
                            new MiyooControlRow("L2 / R2 + D-PAD", "Slow precision aim"),
                            new MiyooControlRow("L1 / R1", "1-step fine aim"),
                            new MiyooControlRow("A", "Fire / Claude's Flippers"),
                            new MiyooControlRow("X (hold)", "Fast-Forward"),
                            new MiyooControlRow("Y", "Toggle Zoom"),
                            new MiyooControlRow("START / B", "Pause / Options"),
                            new MiyooControlRow("MENU", "Save level & exit")
                        },
                        "MENUS & SYSTEM",
                        new[]
                        {
                            new MiyooControlRow("D-PAD", "Navigate menus"),
                            new MiyooControlRow("A / B", "Confirm / Back"),
                            new MiyooControlRow("L1 / R1", "Switch pages"),
                            new MiyooControlRow("MENU", "Exit to OnionOS")
                        }
                    );
            }
        }
#endif

        // 00198eb8
        public void LoadGames()
        {
            // Port: the original read net_content/<res>/ per language; the port's banners are identical
            // across versions and untranslated, so they live once at the content root.
            string aDir = "net_content/";
            XMLParser aParser = new XMLParser();
            if (!aParser.OpenFile(aDir + "more_games.xml"))
            {
                return;
            }
            string aText = "";
            XMLElement anElement = new XMLElement();
            while (aParser.NextElement(ref anElement))
            {
                if (anElement.mType == XMLElementType.TYPE_START)
                {
                    aText = "";
                    if (anElement.mValue == "entry")
                    {
                        anElement.mAttributes.TryGetValue("image", out string anImageName);
                        anElement.mAttributes.TryGetValue("link", out string aLink);
                        if (!string.IsNullOrEmpty(anImageName) && !string.IsNullOrEmpty(aLink))
                        {
                            Image anImage = mApp.GetImage(aDir + anImageName, false);
                            if (anImage != null)
                            {
                                mListWidget.AddRow(anImage, GetPortLink(anImageName, aLink));
                            }
                        }
                    }
                }
                else if (anElement.mType == XMLElementType.TYPE_END)
                {
                    if (anElement.mValue == "lexText")
                    {
                        mLexText = aText;
                    }
                    aText = "";
                }
                else if (anElement.mType == XMLElementType.TYPE_ELEMENT)
                {
                    aText += anElement.mValue;
                }
            }
        }

        /// <summary>
        /// Port addition: Some games have different links depending on their platform. This function
        /// returns the appropiate link for defined games.
        /// </summary>
        private static string GetPortLink(string theImageName, string theLink)
        {
            string aName = theImageName.ToLowerInvariant();
            string aWeb;
            string aMobile;
            if (aName.Contains("chuzzle2"))
            {
                aWeb = "https://store.steampowered.com/app/4157840/Chuzzle_2/";
                aMobile = "https://play.google.com/store/apps/details?id=com.raptisoft.Chuzzle2";
            }
            else { 
                return theLink;
            }
            if (OperatingSystem.IsAndroid())
            {
                return aMobile;
            }
            else
            {
                return aWeb;
            }
        }

        // 00199828
        public override void Dispose()
        {
            RemoveAllWidgets(true, true);
            base.Dispose();
        }

        // 0019997c
        public override void Resize(int theX, int theY, int theWidth, int theHeight)
        {
            base.Resize(theX, theY, theWidth, theHeight);
            int aGap = DIALOG_MORE_GAMES_GAP_X;
#if MIYOO
            int warrenW = (Res.IMAGE_WAREN_LARGE != null) ? Res.IMAGE_WAREN_LARGE.mWidth : 360;
            int x = Math.Max(40, CHARACTER_IMAGE_STORY_SCREEN_OFFSET_X[7] + warrenW + aGap);
            int y = GetTop() + 4;
            int w = Math.Max(240, mWidth - x - aGap);
            int h = Math.Max(240, mHeight - y - mBackgroundInsets.mBottom - 4);
            mPanelRect = new TRect(x, y, w, h);
#else
            int x = CHARACTER_IMAGE_STORY_SCREEN_OFFSET_X[7] + Res.IMAGE_WAREN_LARGE.mWidth + aGap;
            int y = GetTop() + Res.FONT_PLAINOUTLINE.GetHeight() * 3;
            int w = mWidth - x - aGap;
            mListWidget.Resize(0, 0, w, mListWidget.GetPreferredHeight());
            mScrollWidget.Resize(x, y, w, mHeight - y - mBackgroundInsets.mBottom);
#endif
            mBackButton.Move(MOREGAMES_BACK_BUTTON_X, MOREGAMES_BACK_BUTTON_Y);
        }

        // 00199ae4
        public override void ButtonDepress(int theId)
        {
            mApp.DoToMenu();
        }

        // 00199b1c
        public override void Draw(Graphics g)
        {
            base.Draw(g);
#if MIYOO
            if (Res.IMAGE_WAREN_LARGE != null)
            {
                g.DrawImage(Res.IMAGE_WAREN_LARGE, CHARACTER_IMAGE_STORY_SCREEN_OFFSET_X[7], CHARACTER_IMAGE_STORY_SCREEN_OFFSET_Y[7]);
            }
            if (!string.IsNullOrEmpty(mLexText) && Res.FONT_PLAINOUTLINE != null)
            {
                g.SetFont(Res.FONT_PLAINOUTLINE);
                g.SetColor(Color.White);
                g.WriteWordWrapped(new TRect(mPanelRect.mX, GetTop(), mPanelRect.mWidth, Res.FONT_PLAINOUTLINE.GetHeight() * 2), mLexText, -1, 0);
            }
            TRect aRect = mPanelRect;
            aRect.Inflate(6, 6);
            if (Res.IMAGE_DLG_TEXTRECT != null)
            {
                g.SetColorizeImages(true);
                g.SetColor(SexyUtil.MakeColor(0, 0x7f));
                SexyUtil.MyDrawImageBox(g, aRect, Res.IMAGE_DLG_TEXTRECT);
                g.SetColorizeImages(false);
            }
            DrawMiyooControlsTable(g, aRect);
#else
#if PEGGLE_IPHONE
            // Port addition (ultrawide): Warren stays in the window's corner when it is wider than the game.
            Graphics aWide = g.Create();
            aWide.ClearClipRect();
            aWide.DrawImage(Res.IMAGE_WAREN_LARGE, CHARACTER_IMAGE_STORY_SCREEN_OFFSET_X[7] + GetLeftCornerShift(), CHARACTER_IMAGE_STORY_SCREEN_OFFSET_Y[7]);
#else
            g.DrawImage(Res.IMAGE_WAREN_LARGE, CHARACTER_IMAGE_STORY_SCREEN_OFFSET_X[7], CHARACTER_IMAGE_STORY_SCREEN_OFFSET_Y[7]);
#endif
            g.SetFont(Res.FONT_PLAINOUTLINE);
            g.SetColor(Color.White);
            g.WriteWordWrapped(new TRect(mScrollWidget.mX, GetTop(), mScrollWidget.mWidth, Res.FONT_PLAINOUTLINE.GetHeight() * 2), mLexText, -1, 0);
            TRect aRect = mScrollWidget.GetRect();
            aRect.Inflate(6, 6);
            g.SetColorizeImages(true);
            g.SetColor(SexyUtil.MakeColor(0, 0x7f));
            SexyUtil.MyDrawImageBox(g, aRect, Res.IMAGE_DLG_TEXTRECT);
            g.SetColorizeImages(false);
#endif
        }

#if MIYOO
        private static void DrawMiyooControlsTable(Graphics g, TRect aRect)
        {
            var data = GetMiyooControlRows();
            Font aKeyFont = Res.FONT_OVERLOAD12OUTLINE ?? Res.FONT_PLAINOUTLINE;
            Font aDescFont = Res.FONT_PLAINOUTLINE ?? aKeyFont;
            if (aKeyFont == null)
            {
                return;
            }
            int padX = 16;
            int padY = 10;
            int colW = (aRect.mWidth - padX * 2) * 35 / 100;
            int xKey = aRect.mX + padX;
            int xDesc = xKey + colW + 8;
            int totalLines = 2 + data.InGame.Length + data.Menus.Length;
            int rowH = Math.Max(24, (aRect.mHeight - padY * 2 - 14) / totalLines);
            int y = aRect.mY + padY;

            // Section 1: In-Game
            g.SetColor(new Color(115, 225, 255));
            g.SetFont(aKeyFont);
            g.DrawString(data.InGameHdr, xKey, y + aKeyFont.GetAscent());
            g.SetColor(new Color(115, 225, 255, 110));
            g.FillRect(xKey, y + rowH - 4, aRect.mWidth - padX * 2, 2);
            y += rowH;

            for (int i = 0; i < data.InGame.Length; i++)
            {
                if ((i & 1) == 0)
                {
                    g.SetColor(new Color(255, 255, 255, 18));
                    g.FillRect(xKey - 6, y, aRect.mWidth - padX * 2 + 12, rowH - 2);
                }
                g.SetFont(aKeyFont);
                g.SetColor(new Color(255, 228, 88));
                g.DrawString(data.InGame[i].Key, xKey, y + aKeyFont.GetAscent() + 2);
                g.SetFont(aDescFont);
                g.SetColor(new Color(245, 250, 255));
                g.DrawString(data.InGame[i].Desc, xDesc, y + aDescFont.GetAscent() + 2);
                y += rowH;
            }

            y += 8;
            // Section 2: Menus & System
            g.SetColor(new Color(115, 225, 255));
            g.SetFont(aKeyFont);
            g.DrawString(data.MenusHdr, xKey, y + aKeyFont.GetAscent());
            g.SetColor(new Color(115, 225, 255, 110));
            g.FillRect(xKey, y + rowH - 4, aRect.mWidth - padX * 2, 2);
            y += rowH;

            for (int i = 0; i < data.Menus.Length; i++)
            {
                if ((i & 1) == 0)
                {
                    g.SetColor(new Color(255, 255, 255, 18));
                    g.FillRect(xKey - 6, y, aRect.mWidth - padX * 2 + 12, rowH - 2);
                }
                g.SetFont(aKeyFont);
                g.SetColor(new Color(255, 228, 88));
                g.DrawString(data.Menus[i].Key, xKey, y + aKeyFont.GetAscent() + 2);
                g.SetFont(aDescFont);
                g.SetColor(new Color(245, 250, 255));
                g.DrawString(data.Menus[i].Desc, xDesc, y + aDescFont.GetAscent() + 2);
                y += rowH;
            }
        }
#endif

        // ---------------------------------------------------------------- port addition: menu navigation

#if MIYOO
        NavTarget INavHandler.NavDefault() => new NavTarget(mBackButton);
#endif

        /// <summary>Port addition (menu navigation): B is the back button.</summary>
        bool INavHandler.NavAction(NavAction theAction)
        {
            if (theAction == NavAction.Back)
            {
                MenuNav.Press(mBackButton);
                return true;
            }
            return false;
        }
    }
}
