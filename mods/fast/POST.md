Acest mod iti permite sa deschizi jocul si sa te conectezi <strong>instant</strong> pe orice server SA-MP, eliminand complet ecranele de introducere, timpii morti de asteptare si <strong>freeze-ul de 2-3 secunde la spawn</strong>.
Cu acest mod, jocul porneste direct la ecranul de incarcare si intri pe server in mai putin de 2 secunde.

<p><span style="display: inline-flex; align-items: center; gap: 7px; background: rgba(63, 180, 106, 0.12); border: 1px solid rgba(63, 180, 106, 0.25); color: #4ade80; padding: 3px 10px; border-radius: 20px; font-size: 13px; font-weight: 600;"><span style="width: 6px; height: 6px; border-radius: 50%; background: #4ade80; display: inline-block;"></span> Versiune curenta: 2.1 <span style="display: inline-flex; align-items: center; gap: 4px; color: #a1a1aa; font-weight: 400; font-size: 12px; margin-left: 2px;"><svg width="12" height="12" viewBox="0 0 24 24" fill="none" stroke="currentColor" stroke-width="2" stroke-linecap="round" stroke-linejoin="round" style="opacity: 0.8; vertical-align: middle;"><rect width="18" height="18" x="3" y="4" rx="2" ry="2"/><line x1="16" x2="16" y1="2" y2="6"/><line x1="8" x2="8" y1="2" y2="6"/><line x1="3" x2="21" y1="10" y2="10"/></svg> 16.10.2026</span></span></p>

<h3>Ce face acest mod?</h3>
Cand pornesti GTA San Andreas si intri pe SA-MP in mod normal, jocul te forteaza sa treci prin:
1. Filmele introductive (logo-ul Nvidia, filmuletele Rockstar).
2. Ecranul legal cu drepturile de autor (fade-in lent, timp de afisare, fade-out).
3. Reincarcarea ecranului de splash screen.
4. Un timer nativ SA-MP hardcodat de <strong>3 secunde</strong> (3000ms) care amana conectarea dupa ce jocul s-a deschis.
5. <strong>Freeze-ul nativ de 2-3 secunde (0.0 FPS) la spawn:</strong> SA-MP apeleaza un ciclu intern de asteptare (<code>Sleep(1)</code>) pe thread-ul principal cand se incarca skin-ul si obiectele din zona, blocand complet jocul pana cand expira numaratorul.

<strong>Fast Connect elimina toti acesti timpi morti:</strong>
Jocul porneste <strong>instantaneu</strong> direct in bara de incarcare SA-MP, conectarea la server se face pe loc, iar la spawn nu mai exista niciun freeze.

<h3>De ce Fast Connect in loc de crashes.asi sau alte moduri?</h3>
Modul <code>crashes.asi</code> avea o functie similara de pornire rapida, insa venea la pachet cu multe modificari agresive si nedorite: reducea grafica jocului, dezactiva umbrele si norii, apasa taste false (F6 / ESC) la pornire, reseta luminozitatea monitorului la fiecare cateva secunde si trimitea date prin internet.

In plus, alte moduri de streaming (cum ar fi <code>ImprovedStreaming</code>) <strong>nu</strong> rezolva freeze-ul la conectare/spawn, acesta fiind rezolvat in trecut doar de <code>SAMP Addon</code>. <strong>Fast Connect</strong> aduce aceasta solutie direct intr-un mod curat si usor:

<ul>
    <li><strong>Zero Freeze la Spawn:</strong> Tehnica inspirata din SA-MP Addon ce decupleaza apelurile blocante de sleep si pompeaza coada de streaming GTA SA instantaneu in 0ms.</li>
    <li><strong>Grafica ramane 100% intacta:</strong> Nu modifica umbrele, reflexiile, distanta de randare a obiectelor sau luminozitatea.</li>
    <li><strong>100% Curat si Offline:</strong> Nu acceseaza internetul, nu are telemetrie si nu creeaza fisiere de configurare inutile in joc.</li>
    <li><strong>Compatibilitate Totala:</strong> Functioneaza impecabil cu SAMPFUNCS, moduri grafice (Timecyc, Colormod, Skyfix) si moduri de radar/harta.</li>
</ul>

[info title="Fast Connect / Fast Start"]
<h2>Instalare Fast Connect</h2>
[number]Acest mod are nevoie de un <strong>ASI Loader</strong> instalat in joc (cum ar fi <strong>Silent's ASI Loader</strong> sau fisierele <code>vorbisFile.dll</code> / <code>vorbisHooked.dll</code>).[/number]

[number]Copieaza fisierul <strong>fast.asi</strong> in folderul principal al jocului 📁GTA San Andreas (sau in folderul 📁modloader).[/number]
[/info]

[alert-announce]<strong>Update v2.1 (16.10.2026):</strong> Freeze-ul de 2-3 secunde la conectare si spawn a fost complet eliminat (optimizare sincronizare streaming preluata din SAMP Addon).[/alert-announce]

[alert-box]Modul functioneaza pe orice versiune de SA-MP (0.3.7-R1, R2, R3, R4, R5, 0.3.DL) si singleplayer.[/alert-box]
