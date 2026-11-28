import io
import time
import requests

ESP32_LYD_URL = "http://192.168.0.102:85"


def snakk(tekst, client):
    pcm = client.audio.speech.create(
        model="gpt-4o-mini-tts",
        voice="marin",
        input=tekst,
        instructions="Speak naturally and clearly.",
        response_format="pcm",
    ).content

    if not pcm:
        return

    try:
        svar = requests.post(f"{ESP32_LYD_URL}/audio", data=io.BytesIO(pcm), timeout=(2, 30))
    except requests.RequestException as feil:
        print(f"ADVARSEL: fikk ikke kontakt med lydkortet på {ESP32_LYD_URL}: {feil}")
        return

    if svar.status_code != 200:
        print(f"ADVARSEL: lydkortet svarte {svar.status_code}: {svar.text.strip()}")
        return

    vent_til_ferdig(int(svar.text.split()[1]) / 1000)


def vent_til_ferdig(sekunder):
    time.sleep(max(sekunder - 0.3, 0))
    slutt = time.monotonic() + 3.3
    while time.monotonic() < slutt:
        try:
            if requests.get(f"{ESP32_LYD_URL}/status", timeout=2).text.strip() == "IDLE":
                return
        except requests.RequestException:
            pass
        time.sleep(0.1)
