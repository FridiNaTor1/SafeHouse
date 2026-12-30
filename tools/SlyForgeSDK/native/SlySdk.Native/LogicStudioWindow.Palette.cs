using System.Globalization;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;

namespace SlySdk.Native;

internal partial class LogicStudioWindow
{
    private readonly record struct NodeText(string Dutch, string English, string HelpNl, string HelpEn, string Terms = "");

    private static NodeText Press(string keyNl, string keyEn, string aliases = "") => new(
        keyNl + " ingedrukt", "On " + keyEn + " press",
        $"Start een keer wanneer je {keyNl} indrukt. Laat los en druk opnieuw voor een volgende keer.",
        $"Runs once when you press {keyEn}. Release and press again to repeat.", "button knop press toets " + aliases);

    private static NodeText Release(string keyNl, string keyEn, string aliases = "") => new(
        keyNl + " losgelaten", "On " + keyEn + " release",
        $"Start een keer zodra je {keyNl} loslaat.", $"Fires once when you release {keyEn}.",
        "button knop release toets loslaten " + aliases);

    private static NodeText Held(string keyNl, string keyEn, string aliases = "") => new(
        keyNl + " vasthouden", "Is " + keyEn + " held?",
        $"Geeft Ja zolang je {keyNl} ingedrukt houdt. Verbind de uitkomst met een voorwaarde.",
        $"Outputs True while you hold {keyEn}. Connect the result to a condition.", "hold button knop toets " + aliases);

    private static NodeText AxisText(string stickNl, string stickEn, string axis) => new(
        $"{stickNl} · {axis}", $"{stickEn} · {axis}",
        $"Leest de {axis}-as van de {stickNl.ToLowerInvariant()}. De waarde loopt van −1 tot 1 met 0 in het midden.",
        $"Reads the {axis} axis of the {stickEn.ToLowerInvariant()}. The value ranges from −1 to 1 with 0 at the centre.",
        "stick joystick thumbstick controller as axis");

    private static NodeText PositionText(bool player, string axis) => player
        ? new($"Speler · {axis}", $"Player · {axis}",
            $"Geeft de positie van de speler langs {axis} in cm vanaf het startpunt van de speler.",
            $"Returns the player's {axis} coordinate in cm relative to the player's starting point.", "positie position coordinate cm")
        : new($"Object · {axis}", $"Object · {axis}",
            $"Geeft de huidige positie van de plaatsing langs {axis} in cm vanaf het startpunt van de speler.",
            $"Returns the placement's current {axis} coordinate in cm relative to the player's starting point.", "positie position coordinate cm");

    private static NodeText NodeDescription(LogicKind kind) => kind switch
    {
        LogicKind.WaterEnter => new("Water raken", "Touch water",
            "Eerste contact met water, ook zonder fatale reactie.", "First contact with water, including nonfatal contact.", "water aanraken splash nat te water in water raakt drown"),
        LogicKind.Drown => new("Verdrinken", "Drown",
            "De game accepteert de verdrinkreactie. Het water raken op zich telt niet.", "The game accepts the drowning reaction. Water contact alone does not count.", "verdrinkt drowned drowning water dood"),
        LogicKind.Hit => new("Geraakt worden", "Take a hit",
            "De game accepteert een treffer, ook als bescherming het verlies van leven voorkomt.", "The game accepts a hit, even when protection prevents health loss.", "gehit hit damage geraakt pijn schade health"),
        LogicKind.Burn => new("Vlam vatten", "Catch fire",
            "Start van een geaccepteerde brandreactie. Eén melding per reactie.", "Fires once when the game accepts a burn reaction.", "in brand staan fire burning vlammen vuur verbrand on fire"),
        LogicKind.Respawn => new("Opnieuw verschijnen", "Respawn",
            "Herstel na de dood in dezelfde wereld.", "Recovery after death in the same world.", "revive respawn herleven terugkeren"),
        LogicKind.Jump => new("Springen", "Jump",
            "Wanneer de game de sprong van de speler start.", "When the game starts a player jump.", "springen sprong jump airborne"),
        LogicKind.Land => new("Landen", "Land",
            "De speler komt na de sprong terug op de grond.", "The player returns to the ground after a jump.", "landing raakt grond landing landen"),
        LogicKind.Death => new("Sterven", "Die",
            "Een treffer put het leven van de speler uit.", "An accepted hit depletes the player's health.", "dood gestorven death killed dead"),
        LogicKind.VehicleEnter => new("Instappen", "Start driving",
            "Wanneer je de besturing van een modvoertuig overneemt.", "When you take control of a mod vehicle.", "enter car vehicle auto instappen drive"),
        LogicKind.VehicleExit => new("Uitstappen", "Stop driving",
            "Wanneer je de besturing van het modvoertuig verlaat.", "When you give up control of a mod vehicle.", "exit car vehicle auto uitstappen stop drive"),
        LogicKind.OnTrue => new("Wordt waar", "Becomes true",
            "Verbind een voorwaarde. Start één keer zodra ze van nee naar ja gaat, ook als ze bij de eerste meting al waar is.", "Connect a condition. Trigger once on the rising edge, including an initially true condition.", "when if compare custom condition event voorwaarde rising"),
        LogicKind.OnFalse => new("Wordt onwaar", "Becomes false",
            "Start alleen als de voorwaarde van ja naar nee gaat.", "Fires only when the condition changes from true to false.", "when if compare custom condition event voorwaarde falling"),
        LogicKind.OnChange => new("Ja of nee verandert", "Boolean changes",
            "Start bij elke verandering na de eerste meting.", "Fires on either transition after the first sample.", "toggle changed boolean custom voorwaarde"),
        LogicKind.NumberChanged => new("Getal verandert", "Number changed",
            "Vergelijk elke meting met de vorige. De eerste meting start geen actie.", "Compare consecutive values. The first sample does not trigger an action.", "score value changed gewijzigd variabele"),
        LogicKind.OnSignal => new("Eigen trigger", "Custom trigger",
            "Ontvang een signaal uit deze mod. Alle ontvangers met dezelfde naam reageren.", "Receive a signal from this mod. All receivers with this name respond.", "custom event receive signal trigger eigen gebeurtenis ontvangen dispatch"),
        LogicKind.SendSignal => new("Trigger versturen", "Send trigger",
            "Stuur een signaal naar de gelijknamige knopen binnen deze mod. De huidige reeks loopt door.", "Signal matching receivers in this mod. The current action chain continues.", "custom event emit broadcast send signal trigger verzenden"),
        LogicKind.IsDriving => new("Bestuurt voertuig", "Driving vehicle",
            "Ja zolang je een modvoertuig bestuurt.", "True while you control a mod vehicle.", "drive driving car vehicle auto"),
        LogicKind.PlayerSpeed => new("Grondsnelheid", "Ground speed",
            "Horizontale snelheid van de speler in cm/s. Bij ontbrekende snelheid krijg je 0.", "Player speed across the ground in cm/s. Returns 0 if velocity is unavailable.", "movement snelheid velocity running sprint"),
        LogicKind.VerticalSpeed => new("Stijgsnelheid", "Vertical speed",
            "Verticale snelheid in cm/s. Negatief bij vallen. Bij ontbrekende snelheid krijg je 0.", "Vertical speed in cm/s. Negative when falling. Returns 0 if unavailable.", "jump velocity falling vallen springen z"),
        LogicKind.SupportsEvents => new("Speltriggers beschikbaar", "Game triggers available",
            "Ja als de actieve speler de uitgebreide spelgebeurtenissen doorgeeft. Gebruik dit om een alternatief te kiezen.", "True when the controlled player supplies extended game events. Use it to choose a fallback.", "version safehouse capability support fallback beschikbaar"),
        LogicKind.PressL3 => Press("L3", "L3"),
        LogicKind.PressR3 => Press("R3", "R3"),
        LogicKind.ReleaseL1 => Release("L1", "L1"),
        LogicKind.ReleaseR1 => Release("R1", "R1"),
        LogicKind.ReleaseL2 => Release("L2", "L2"),
        LogicKind.ReleaseR2 => Release("R2", "R2"),
        LogicKind.ReleaseCross => Release("Kruis", "Cross", "X × kruisje"),
        LogicKind.ReleaseSquare => Release("Vierkant", "Square", "□ vierkantje"),
        LogicKind.ReleaseCircle => Release("Cirkel", "Circle", "○ rondje"),
        LogicKind.ReleaseTriangle => Release("Driehoek", "Triangle", "△ driehoekje"),
        LogicKind.ReleaseUp => Release("D-pad omhoog", "D-pad up", "↑ boven"),
        LogicKind.ReleaseDown => Release("D-pad omlaag", "D-pad down", "↓ onder"),
        LogicKind.ReleaseLeft => Release("D-pad links", "D-pad left", "←"),
        LogicKind.ReleaseRight => Release("D-pad rechts", "D-pad right", "→"),
        LogicKind.ReleaseL3 => Release("L3", "L3"),
        LogicKind.ReleaseR3 => Release("R3", "R3"),
        LogicKind.HeldL2 => Held("L2", "L2"),
        LogicKind.HeldR2 => Held("R2", "R2"),
        LogicKind.HeldCircle => Held("Cirkel", "Circle", "○ rondje"),
        LogicKind.HeldTriangle => Held("Driehoek", "Triangle", "△ driehoekje"),
        LogicKind.HeldUp => Held("D-pad omhoog", "D-pad up", "↑ boven"),
        LogicKind.HeldDown => Held("D-pad omlaag", "D-pad down", "↓ onder"),
        LogicKind.HeldLeft => Held("D-pad links", "D-pad left", "←"),
        LogicKind.HeldRight => Held("D-pad rechts", "D-pad right", "→"),
        LogicKind.HeldL3 => Held("L3", "L3"),
        LogicKind.HeldR3 => Held("R3", "R3"),
        LogicKind.Start => new("Bij de start", "On start",
            "Start de reeks één keer wanneer de wereld klaar is.", "Runs this sequence once when the world is ready.", "begin play spawn"),
        LogicKind.EnterRadius => new("Gebied betreden", "Enter area",
            "Start bij binnenkomst, ook als je er al begint. De afstand telt het hoogteverschil mee.",
            "Runs on entry, including when you start inside. Distance includes height.", "radius trigger straal near naderen"),
        LogicKind.LeaveRadius => new("Gebied verlaten", "Leave area",
            "Start zodra je van binnen naar buiten gaat. Kies hetzelfde gebied als bij de ingang om een actie terug te draaien.",
            "Runs when you cross from inside to outside. Use the same area as the entry event to reverse an action.",
            "radius trigger exit straal weggaan"),
        LogicKind.PressL1 => Press("L1", "L1"),
        LogicKind.PressR1 => Press("R1", "R1"),
        LogicKind.PressL2 => Press("L2", "L2"),
        LogicKind.PressR2 => Press("R2", "R2"),
        LogicKind.PressCross => Press("Kruis", "Cross", "X × kruisje"),
        LogicKind.PressSquare => Press("Vierkant", "Square", "□ vierkantje"),
        LogicKind.PressCircle => Press("Cirkel", "Circle", "○ rondje"),
        LogicKind.PressTriangle => Press("Driehoek", "Triangle", "△ driehoekje"),
        LogicKind.PressUp => Press("D-pad omhoog", "D-pad up", "↑ boven"),
        LogicKind.PressDown => Press("D-pad omlaag", "D-pad down", "↓ onder"),
        LogicKind.PressLeft => Press("D-pad links", "D-pad left", "←"),
        LogicKind.PressRight => Press("D-pad rechts", "D-pad right", "→"),
        LogicKind.AfterTime => new("Eenmalige timer", "One-shot timer",
            "Start één keer na de ingestelde tijd. Gebruik Wachten voor een pauze midden in een reeks.",
            "Runs once after the chosen time. Use Wait for a pause in the middle of a sequence.", "na tijd after seconds delay"),
        LogicKind.Every => new("Herhaaltimer", "Repeating timer",
            "Start de reeks telkens na dit interval in spelseconden. Per gebeurtenis kan één uitvoering wachten.",
            "Runs the sequence at this interval in game seconds. Each event can queue one more run.", "every repeat interval periodiek elke"),
        LogicKind.Branch => new("Als … dan", "Branch",
            "Verbind een ja-nee-uitkomst met Voorwaarde. Alleen de passende tak gaat verder. Een lege tak stopt de reeks.",
            "Connect a Boolean result to Condition. Only the matching branch runs. An empty branch ends the sequence.", "if else dan anders keuze split"),
        LogicKind.Delay => new("Wachten", "Wait",
            "De volgende actie start na deze wachttijd. Andere gebeurtenissen blijven in de wachtrij.",
            "The next action starts after this delay. Other events stay in the queue.", "delay pauze sleep timer"),
        LogicKind.Message => new("Bericht tonen", "Show message",
            "Toont je tekst op de HUD. Gebruik 1 tot 48 gewone tekens zonder accenten of emoji.",
            "Displays text on the HUD. Use 1 to 48 printable ASCII characters without accents or emoji.",
            "hud text tekst show print"),
        LogicKind.ClearMessage => new("Bericht wissen", "Clear message",
            "Verwijdert het huidige HUD-bericht van je mod.", "Clears your mod's current HUD message.", "hud tekst text hide verbergen"),
        LogicKind.Rotate => new("Draaien", "Rotate",
            "Draait de plaatsing rond de verticale as. Een negatieve hoek keert de richting om.",
            "Turns the placement around its vertical axis. Use a negative angle to reverse direction.", "rotation yaw hoek turn rotatie"),
        LogicKind.MoveUp => new("Hoogte wijzigen", "Move vertically",
            "Verplaatst het object langs Z. Gebruik een negatieve waarde om het te laten zakken.",
            "Moves the object along Z. Enter a negative value to lower it.", "move lift omhoog omlaag zakken Z verplaatsen"),
        LogicKind.MoveX => new("Langs X", "Move along X",
            "Verschuift het object langs de X-as van de wereld. Een negatieve waarde keert de richting om.",
            "Moves the object along the world X axis. Use a negative value to reverse direction.", "move verplaatsen schuiven"),
        LogicKind.MoveY => new("Langs Y", "Move along Y",
            "Verschuift het object langs de Y-as van de wereld. Een negatieve waarde keert de richting om.",
            "Moves the object along the world Y axis. Use a negative value to reverse direction.", "move verplaatsen schuiven"),
        LogicKind.ResetPose => new("Terug naar start", "Return to start",
            "Herstelt de oorspronkelijke positie en draaiing van deze plaatsing.",
            "Restores the original position and rotation of this placement.", "reset pose terugkeren herstel home"),
        LogicKind.Object => new("Object", "Object",
            "Kies een object. Verbind de lichtblauwe uitgang met elke knoop die dit object gebruikt.",
            "Choose an object. Connect the light blue output to each node that uses it.", "reference model verwijzing target doel"),
        LogicKind.IsNear => new("Binnen bereik", "In range",
            "Geeft Ja binnen of op de straal, inclusief het hoogteverschil. Gebruik dit als voorwaarde.",
            "Outputs True inside or on the radius, including height. Use this as a condition.", "near radius distance afstand straal"),
        LogicKind.Distance => new("Afstand tot speler", "Player distance",
            "Meet de afstand van de speler tot het object in cm, inclusief het hoogteverschil.",
            "Measures the distance in cm between the player and the object, including height.", "afstand object cm"),
        LogicKind.ObjectX => PositionText(false,"X"),
        LogicKind.ObjectY => PositionText(false,"Y"),
        LogicKind.ObjectZ => PositionText(false,"Z"),
        LogicKind.ObjectYaw => new("Draaihoek object", "Object yaw",
            "Leest de huidige draaiing van de plaatsing rond de verticale as in graden.",
            "Reads the placement's current rotation around the vertical axis in degrees.", "rotation angle hoek degrees graden"),
        LogicKind.PlayerX => PositionText(true,"X"),
        LogicKind.PlayerY => PositionText(true,"Y"),
        LogicKind.PlayerZ => PositionText(true,"Z"),
        LogicKind.Elapsed => new("Verstreken tijd", "Elapsed time",
            "Geeft het aantal verstreken spelseconden in deze wereld.", "Returns the elapsed game time in seconds in this world.", "seconds seconden timer"),
        LogicKind.LeftX => AxisText("Linkerstick","Left stick","X"),
        LogicKind.LeftY => AxisText("Linkerstick","Left stick","Y"),
        LogicKind.RightX => AxisText("Rechterstick","Right stick","X"),
        LogicKind.RightY => AxisText("Rechterstick","Right stick","Y"),
        LogicKind.HeldL1 => Held("L1","L1"),
        LogicKind.HeldR1 => Held("R1","R1"),
        LogicKind.HeldCross => Held("Kruis","Cross","X × kruisje"),
        LogicKind.HeldSquare => Held("Vierkant","Square","□ vierkantje"),
        LogicKind.True => new("Ja", "True", "Geeft altijd Ja.", "Always outputs True.", "waar bool boolean"),
        LogicKind.False => new("Nee", "False", "Geeft altijd Nee.", "Always outputs False.", "onwaar bool boolean"),
        LogicKind.Not => new("Niet", "Not", "Keert Ja en Nee om.", "Reverses True and False.", "invert bool omkeren !"),
        LogicKind.And => new("En", "And", "Geeft alleen Ja als A én B Ja zijn.", "True only when both A and B are True.", "beide both &&"),
        LogicKind.Or => new("Of", "Or", "Geeft Ja als minstens één ingang Ja is.", "True when at least one input is True.", "either ||"),
        LogicKind.Xor => new("Exclusief of", "Exclusive or", "Geeft Ja als precies één ingang Ja is.",
            "True when exactly one input is True.", "xor"),
        LogicKind.Less => new("Kleiner dan", "Less than", "Geeft Ja als A kleiner is dan B.", "True if A is less than B.", "<"),
        LogicKind.LessEqual => new("Kleiner of gelijk", "Less or equal", "Geeft Ja als A hoogstens B is.", "True if A is at most B.", "<= ≤"),
        LogicKind.Greater => new("Groter dan", "Greater than", "Geeft Ja als A groter is dan B.", "True if A is greater than B.", ">"),
        LogicKind.GreaterEqual => new("Groter of gelijk", "Greater or equal", "Geeft Ja als A minstens B is.", "True if A is at least B.", ">= ≥"),
        LogicKind.Equal => new("Gelijk aan", "Equal", "Vergelijkt exact. Kies Bijna gelijk voor gemeten waarden.",
            "Tests for an exact match. Use Nearly equal for measured values.", "= == exact"),
        LogicKind.NotEqual => new("Ongelijk aan", "Not equal", "Geeft Ja als A en B niet exact gelijk zijn.",
            "True if A and B differ by any amount.", "!= ≠"),
        LogicKind.NearlyEqual => new("Bijna gelijk", "Nearly equal",
            "Geeft Ja als het verschil tussen A en B hoogstens de tolerantie is.",
            "True when the absolute difference between A and B is at most the tolerance.", "approx tolerance marge tolerantie ≈"),
        LogicKind.Number => new("Getal", "Number", "Kies één vaste waarde en verbind die met een of meer groene ingangen.",
            "Set one constant number and connect it to one or more green inputs.", "waarde float constant literal"),
        LogicKind.Add => new("Optellen", "Add", "Telt A en B op.", "Adds A and B.", "som plus sum +"),
        LogicKind.Subtract => new("Aftrekken", "Subtract", "Trekt B af van A.", "Subtracts B from A.", "verschil minus - −"),
        LogicKind.Multiply => new("Vermenigvuldigen", "Multiply", "Vermenigvuldigt A met B.", "Multiplies A by B.", "maal times product * ×"),
        LogicKind.Divide => new("Delen", "Divide", "Deelt A door B. Delen door nul geeft 0.", "Divides A by B. Division by zero returns 0.", "delen division / ÷"),
        LogicKind.Min => new("Minimum", "Minimum", "Kiest het kleinste getal.", "Returns the smaller number.", "kleinste min"),
        LogicKind.Max => new("Maximum", "Maximum", "Kiest het grootste getal.", "Returns the larger number.", "grootste max"),
        LogicKind.Absolute => new("Absolute waarde", "Absolute value", "Laat het minteken weg. Zo wordt −5 gelijk aan 5.",
            "Removes the minus sign. For example, −5 becomes 5.", "abs"),
        LogicKind.Negate => new("Teken omkeren", "Negate", "Maakt 5 negatief en −5 positief.", "Changes 5 to −5 and −5 to 5.", "negatief minus"),
        LogicKind.Floor => new("Naar beneden", "Round down", "Rondt af naar het gehele getal eronder. Zo wordt −1,2 gelijk aan −2.",
            "Rounds down to an integer. For example, −1.2 becomes −2.", "afronden floor"),
        LogicKind.Ceil => new("Naar boven", "Round up", "Rondt af naar het gehele getal erboven. Zo wordt 1,2 gelijk aan 2.",
            "Rounds up to an integer. For example, 1.2 becomes 2.", "afronden ceil"),
        LogicKind.Round => new("Afronden", "Round", "Rondt af naar het dichtste gehele getal. Halven gaan van nul af.",
            "Rounds to the nearest integer. Halfway values round away from zero.", "integer"),
        LogicKind.SquareRoot => new("Vierkantswortel", "Square root", "Geeft de wortel. Een negatief getal geeft 0.",
            "Returns the square root. Negative inputs return 0.", "wortel sqrt √"),
        LogicKind.Power2 => new("Kwadraat", "Square", "Vermenigvuldigt het getal met zichzelf.", "Multiplies the number by itself.", "power macht squared x²"),
        LogicKind.Sine => new("Sinus", "Sine", "Berekent de sinus van een hoek in graden.", "Returns the sine of an angle in degrees.", "sin hoek angle"),
        LogicKind.Cosine => new("Cosinus", "Cosine", "Berekent de cosinus van een hoek in graden.", "Returns the cosine of an angle in degrees.", "cos hoek angle"),
        LogicKind.Atan2 => new("Hoek uit Y en X", "Angle from Y and X",
            "Berekent de richting in graden uit Y en X. Vul eerst Y in.", "Returns the direction in degrees from Y and X. Enter Y first.", "atan2 arctan angle"),
        LogicKind.Clamp => new("Begrenzen", "Clamp", "Houdt de waarde tussen beide grenzen. De volgorde van de grenzen maakt niet uit.",
            "Keeps a value between two bounds. The order of the bounds does not matter.", "limit min max restrict"),
        LogicKind.Lerp => new("Interpoleren", "Interpolate", "Factor 0 geeft het begin, 1 het einde en 0,5 het midden.",
            "A factor of 0 returns the start, 1 the end and 0.5 the midpoint.", "lerp blend mix mengen"),
        LogicKind.Select => new("Getal kiezen", "Select number", "Kiest A bij Ja of B bij Nee. Verbind een uitkomst met Voorwaarde.",
            "Selects A for True or B for False. Connect a Boolean result to Condition.", "if else select keuze"),
        LogicKind.ReadVariable => new("Variabele lezen", "Read variable",
            "Leest de waarde die bij deze naam hoort. Iedere variabele begint op 0 per wereld.",
            "Reads the value stored under this name. Each variable starts at 0 in each world.", "get score teller counter"),
        LogicKind.SetVariable => new("Variabele instellen", "Set variable",
            "Vervangt de waarde onder deze naam. Gebruik dezelfde naam om de waarde terug te lezen.",
            "Replaces the value under this name. Read it back using the same name.", "set write score schrijven teller"),
        LogicKind.AddVariable => new("Variabele verhogen", "Add to variable",
            "Telt de waarde op bij de variabele. Gebruik een negatief getal om af te trekken.",
            "Adds to the variable. Use a negative amount to subtract.", "increase score increment count teller"),
        _ => throw new ArgumentOutOfRangeException(nameof(kind))
    };

    internal static string PlanTitle(LogicKind kind,bool dutch)
    {
        var item=NodeDescription(kind);
        return dutch ? item.Dutch : item.English;
    }

    private string KindName(LogicKind kind)
    {
        var item = NodeDescription(kind);
        return T(item.Dutch, item.English);
    }

    private string NodeHint(LogicKind kind)
    {
        var item = NodeDescription(kind);
        return T(item.HelpNl, item.HelpEn);
    }

    private static readonly (string Key, string Dutch, string English)[] NodeGroups =
    [
        ("Player","Speler","Player"), ("Triggers","Triggers","Triggers"),
        ("Events","Gebeurtenissen","Events"), ("Flow","Volgorde","Flow"),
        ("Motion","Beweging","Motion"), ("Scene","Scène","Scene"), ("Input","Invoer","Input"),
        ("Logic","Logica","Logic"), ("Compare","Vergelijken","Compare"), ("Math","Rekenen","Math"),
        ("Memory","Geheugen","Memory")
    ];

    private string GroupName(LogicKind kind) => GroupName(LogicGraph.Group(kind));
    private string GroupName(string group)
    {
        foreach (var category in NodeGroups)
            if (category.Key == group) return T(category.Dutch, category.English);
        return group;
    }

    // One vocabulary for both the card sockets and inspector. Units and limits
    // are added by the inspector from the actual graph contract.
    private string ParameterName(LogicKind kind, string input) => input switch
    {
        "duration" => T("Duur", "Duration"),
        "value" => kind switch
        {
            LogicKind.Rotate => T("Draaiing", "Turn"),
            LogicKind.MoveX => T("Afstand X", "Offset X"),
            LogicKind.MoveY => T("Afstand Y", "Offset Y"),
            LogicKind.MoveUp => T("Afstand Z", "Offset Z"),
            LogicKind.EnterRadius or LogicKind.LeaveRadius or LogicKind.IsNear => T("Straal", "Radius"),
            LogicKind.Delay => T("Wachttijd", "Wait"),
            LogicKind.AfterTime => T("Na", "After"),
            LogicKind.Every => "Interval",
            LogicKind.AddVariable => T("Erbij", "Amount"),
            _ => T("Waarde","Value")
        },
        "a" => kind switch
        {
            LogicKind.Atan2 => "Y",
            LogicKind.Lerp => T("Begin","Start"),
            LogicKind.Select => T("A bij ja","A if true"),
            LogicKind.Sine or LogicKind.Cosine => T("Hoek","Angle"),
            LogicKind.Absolute or LogicKind.Negate or LogicKind.SquareRoot or LogicKind.Power2 or
                LogicKind.Floor or LogicKind.Ceil or LogicKind.Round or LogicKind.Clamp => T("Waarde","Value"),
            _ => "A"
        },
        "b" => kind switch
        {
            LogicKind.Atan2 => "X",
            LogicKind.Clamp => T("Minimum","Lower"),
            LogicKind.Lerp => T("Einde","End"),
            LogicKind.Select => T("B bij nee","B if false"),
            _ => "B"
        },
        "c" => kind switch
        {
            LogicKind.Clamp => T("Maximum","Upper"),
            LogicKind.NearlyEqual => T("Tolerantie","Tolerance"),
            LogicKind.Lerp => "Factor",
            _ => "C"
        },
        _ => PortName(input)
    };

    private bool paletteVisible, changingFilters;
    private string? paletteProject;
    private readonly Dictionary<LogicKind, Button> paletteButtons = [];

    private void RenderNodeShelf()
    {
        // Refresh also runs after edits, links and undo. Keep the existing
        // controls, focus and scroll position unless the actual list changed.
        var latest = string.Join(",", ProjectSignals());
        bool sameTriggers = latest == triggerRevision;
        triggerRevision = latest;
        if (paletteVisible && sameTriggers && (paletteProject == Document.PackageId || grouping != null))
        {
            paletteProject = Document.PackageId;
            return;
        }
        paletteVisible = true;
        NodeFilters.Visibility = Visibility.Visible;
        if (NodeCategory.Items.Count == 0)
        {
            NodePlaceholder.Text = T("Zoek · Ctrl+F", "Find · Ctrl+F");
            NodeSearch.ToolTip = T("Ctrl+Spatie zoekt knopen en triggers uit deze mod. Typ een nieuwe naam om een trigger te maken.",
                "Ctrl+Space finds nodes and this mod’s triggers. Type a new name to create a trigger.");
            NodeCategory.ToolTip = T("Filter op groep", "Filter by group");
            ClearSearch.ToolTip = T("Alle filters wissen (Esc)", "Clear filters (Esc)");
            AutomationProperties.SetName(NodeSearch, T("Knopen zoeken", "Find nodes"));
            AutomationProperties.SetHelpText(NodeSearch, (string)NodeSearch.ToolTip);
            AutomationProperties.SetName(NodeCategory, (string)NodeCategory.ToolTip);
            AutomationProperties.SetName(ClearSearch, (string)ClearSearch.ToolTip);
            NodeCategory.Items.Add(T("Alle groepen","All groups"));
            foreach (var group in NodeGroups) NodeCategory.Items.Add(GroupName(group.Key));
        }
        if (paletteProject != Document.PackageId)
        {
            paletteProject = Document.PackageId;
            ResetNodeFilters();
        }
        RenderMatches();
    }

    private void ResetNodeFilters()
    {
        changingFilters = true;
        try { NodeSearch.Clear(); NodeCategory.SelectedIndex = 0; }
        finally { changingFilters = false; }
    }

    private void ClearNodeFilters(object sender, RoutedEventArgs e)
    {
        ResetNodeFilters();
        RenderMatches();
        NodeSearch.Focus();
    }

    private void NodeFilterChanged(object sender, RoutedEventArgs e)
    {
        if (paletteVisible && !changingFilters && !refreshing) RenderMatches();
    }

    private void PaletteShortcut(object sender, KeyEventArgs e)
    {
        if (busy || refreshing || !paletteVisible || drag != null || e.Handled) return;
        if (CompleteTrigger(e)) { e.Handled = true; return; }
        if ((e.Key is Key.F or Key.Space) && Keyboard.Modifiers == ModifierKeys.Control)
        {
            e.Handled = true;
            NodeSearch.Focus();
            NodeSearch.SelectAll();
            return;
        }
        if (Keyboard.Modifiers != ModifierKeys.None) return;
        if (NodeCategory.IsKeyboardFocusWithin || e.OriginalSource is ComboBox or ComboBoxItem ||
            Keyboard.FocusedElement is ComboBox or ComboBoxItem)
        {
            // Keep Delete local while choosing a category, target object or variable.
            if (e.Key == Key.Delete) e.Handled = true;
            return;
        }
        bool searching = NodeSearch.IsKeyboardFocusWithin || e.OriginalSource == NodeSearch;
        var current = Keyboard.FocusedElement as Button;
        if (!searching && (current?.Tag is not (LogicKind or TriggerSuggestion) || !Shelf.Children.Contains(current))) return;
        if (e.Key == Key.Escape && port == null)
        {
            e.Handled = true;
            ClearNodeFilters(this,e);
            return;
        }
        bool enter = searching && e.Key == Key.Enter;
        if (!enter && e.Key is not (Key.Up or Key.Down)) return;
        e.Handled = true;
        var results = Shelf.Children.OfType<Button>().Where(b => b.Tag is LogicKind or TriggerSuggestion).ToArray();
        if (results.Length == 0) return;
        if (enter)
        {
            if (!e.IsRepeat && NumbersReady())
            {
                results[0].RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                NodeSearch.SelectAll();
            }
            return;
        }
        int index = searching ? -1 : Array.IndexOf(results, current!);
        if (e.Key == Key.Up && index == 0) { NodeSearch.Focus(); return; }
        var target = results[e.Key == Key.Up ? (index < 0 ? results.Length - 1 : index - 1) : Math.Min(index + 1, results.Length - 1)];
        target.BringIntoView();
        target.Focus();
    }

    private static int PaletteRank(LogicKind kind, string query, string[] words)
    {
        if (words.Length == 0) return 0;
        var name = NodeDescription(kind);
        if (new[] { name.Dutch, name.English, kind.ToString() }.Any(
            label => string.Equals(label, query, StringComparison.OrdinalIgnoreCase))) return 0;
        if (name.Terms.Split(' ').Contains(query, StringComparer.OrdinalIgnoreCase)) return 1;
        var group = NodeGroups.First(g => g.Key == LogicGraph.Group(kind));
        string labels = $"{name.Dutch} {name.English} {kind}";
        static bool Match(string haystack, string token) =>
            CultureInfo.InvariantCulture.CompareInfo.IndexOf(haystack, token,
                CompareOptions.IgnoreCase | CompareOptions.IgnoreNonSpace) >= 0;
        if (words.All(word => Match(labels,word))) return 2;
        string search = $"{labels} {name.Terms} {group.Dutch} {group.English}";
        return words.All(word => Match(search,word)) ? 3 : -1;
    }

    private Button PaletteButton(LogicKind kind)
    {
        if (paletteButtons.TryGetValue(kind, out var cached)) return cached;
        string title = KindName(kind);
        string hint = NodeHint(kind);
        var row = new DockPanel();
        var accent = new Border { Background = GroupBrush(kind), Width = 3, CornerRadius = new CornerRadius(1),
            Margin = new Thickness(0,1,7,1) };
        row.Children.Add(accent);
        var plus = new TextBlock { Text = "+", Foreground = Ink("Muted"), FontSize = 15,
            VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(4,0,0,0) };
        DockPanel.SetDock(plus, Dock.Right);
        row.Children.Add(plus);
        row.Children.Add(new TextBlock { Text = title, TextWrapping = TextWrapping.Wrap, VerticalAlignment = VerticalAlignment.Center });
        var add = new Button
        {
            Style = (Style)FindResource("Tool"), Tag = kind, Content = row,
            HorizontalContentAlignment = HorizontalAlignment.Stretch, VerticalContentAlignment = VerticalAlignment.Center,
            Margin = new Thickness(0,0,3,3), Padding = new Thickness(5,3,7,3), MinHeight = 28,
            ToolTip = new TextBlock { Text = hint, TextWrapping = TextWrapping.Wrap, MaxWidth = 295 }
        };
        AutomationProperties.SetName(add, T("Toevoegen · ", "Add · ") + title);
        AutomationProperties.SetHelpText(add, hint);
        AutomationProperties.SetAutomationId(add, "logic-add." + kind);
        add.Click += (_,_) => { if (NumbersReady()) AddNode(kind); };
        AddDrag(add, "node:" + kind);
        paletteButtons.Add(kind, add);
        return add;
    }

    private void RenderMatches()
    {
        string query = NodeSearch.Text.Trim();
        string[] words = query.Split((char[]?)null, StringSplitOptions.RemoveEmptyEntries);
        int selectedGroup = NodeCategory.SelectedIndex - 1;
        NodePlaceholder.Visibility = V(NodeSearch.Text.Length == 0);
        ClearSearch.Visibility = V(NodeSearch.Text.Length != 0 || selectedGroup >= 0);
        var hits = Enum.GetValues<LogicKind>()
            .Where(k => selectedGroup < 0 || LogicGraph.Group(k) == NodeGroups[selectedGroup].Key)
            .Select(k => (Kind:k, Rank:PaletteRank(k, query, words))).Where(item => item.Rank >= 0)
            .OrderBy(item => item.Rank)
            .ThenBy(item => Array.FindIndex(NodeGroups, g => g.Key == LogicGraph.Group(item.Kind)))
            .ToArray();

        Shelf.Children.Clear();
        int special = SuggestSignals(query, selectedGroup, hits.Length);
        ShelfTitle.Text = T("Knopen", "Nodes") + " · " + (hits.Length + special);
        foreach (var group in hits.GroupBy(item => LogicGraph.Group(item.Kind)))
        {
            var heading = Label(Shelf, GroupName(group.Key), true);
            heading.Foreground = GroupBrush(group.First().Kind);
            heading.FontSize = 13;
            heading.Margin = new Thickness(1,6,0,5);
            foreach (var hit in group) Shelf.Children.Add(PaletteButton(hit.Kind));
        }
        if (hits.Length == 0 && special == 0)
        {
            Label(Shelf, T("Geen knopen gevonden. Probeer een andere term of groep.",
                "No nodes found. Try another word or group."));
            Btn(Shelf,T("Filters wissen","Clear filters"), () => ClearNodeFilters(this,new RoutedEventArgs()));
        }
        else
        {
            Label(Shelf, T("Aansluitingen","Ports"),true);
            foreach (var (type, name) in new[]
            {
                (LogicType.Flow,T("Volgorde","Flow")), (LogicType.Number,T("Getal","Number")),
                (LogicType.Bool,T("Ja of nee","True or false")), (LogicType.Object,"Object")
            })
                Label(Shelf, (type == LogicType.Flow ? "▶" : "●") + "   " + name).Foreground = PortBrush(type);
        }
        PaletteScroll.ScrollToTop();
    }
}
