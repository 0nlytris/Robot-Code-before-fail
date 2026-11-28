import asyncio
import json
import random
import requests
from openai import AsyncOpenAI, OpenAI
from openai.helpers import LocalAudioPlayer

import lyd_esp32
from baifunctions import (recognise_person, center_person, navigate_to_person, base_get_latest_frame)

MODEL = "gpt-6-luna"
TRANSCRIBE_MODEL = "gpt-transcribe"
AUDIO_URL = "http://192.168.0.101:81/audio"
RECORD_SECONDS = 4

client = AsyncOpenAI()
audio_client = OpenAI()


#---------------------------------------------
#gets WAV audio from the ESP32 and sends it directly to OpenAI
def listen():
    print("Listening...")

    try:
        response = requests.get(AUDIO_URL, params={"seconds": RECORD_SECONDS}, timeout=RECORD_SECONDS + 5)
        response.raise_for_status()
    except requests.RequestException as error:
        print("Could not get audio from ESP32:", error)
        return None

    try:
        transcription = audio_client.audio.transcriptions.create(model=TRANSCRIBE_MODEL, file=("audio.wav", response.content, "audio/wav"))
    except Exception as error:
        print("OpenAI transcription error:", error)
        return None

    text = transcription.text.strip()
    return text or None

# This part is for playing the audio on the computers speakers.
"""
async def speak(text):
    try:
        async with client.audio.speech.with_streaming_response.create(
            model="gpt-4o-mini-tts",
            voice="marin",
            input=text,
            instructions="Speak naturally and clearly.",
            response_format="pcm",
        ) as response:
            await LocalAudioPlayer().play(response)
    except Exception as error:
        print("TTS error:", error)
"""

#this part is for playing the audio on the Arduino NANO's speakers
async def speak(text):
    try:
        await asyncio.to_thread(lyd_esp32.snakk, text, audio_client)
    except Exception as error:
        print("TTS error:", error)


def see_people():
    """
    Look at the current camera image and return the people
    that can currently be recognised.

    Use this when the user asks who is visible, whether a
    specific person is visible, or asks something that requires
    knowing who is currently in front of the robot.
    """

    return recognise_person()


def centre_on_person(name: str):
    """
    Find a specific person using the camera and try to centre
    that person in the image.

    Args:
        name: The name of the person to find and centre on.

    Use this when the user explicitly asks the robot to find,
    look at, face, or centre itself on a specific person.
    """
    success = center_person(name)
    return {"person": name, "centred": bool(success)}

def look_at_camera():
    """
    Returns a copy of the newest frame from the camera.
    If no frame is available, returns None.
    """
    frame = base_get_latest_frame()

    if frame is None:
        return [ {
            "type": "input_text",
            "text": "No frame available"
        } ]

    return [ {
        "type": "input_image",
        "image_url": ("data:image/jpeg;base64," + frame),
        "detail": "high"  # OpenAI vision detail, separate from ESP32 sensor resolution
        } ]


available_functions = {"see_people": see_people, "centre_on_person": centre_on_person, "navigate_to_person": navigate_to_person, "look_at_camera": look_at_camera}


TOOLS = [
    {
        "type": "function",
        "name": "see_people",
        "description": "Look at the current camera image and return the people that can currently be recognised.",
        "parameters": {
            "type": "object",
            "properties": {},
            "required": [],
            "additionalProperties": False
        },
        "strict": True
    },
    {
        "type": "function",
        "name": "centre_on_person",
        "description": "Find a named person and try to centre that person in the camera image.",
        "parameters": {
            "type": "object",
            "properties": {
                "name": {"type": "string"}
            },
            "required": ["name"],
            "additionalProperties": False
        },
        "strict": True
    },
    {
        "type": "function",
        "name": "look_at_camera",
        "description": (
            "Return the robot's latest camera frame so you can visually inspect "
            "the current scene. Use this whenever answering requires seeing objects, "
            "people, clothing, colours, text, positions, actions, what somebody is "
            "holding, or anything else visible in front of the robot."
        ),
        "parameters": {
            "type": "object",
            "properties": {},
            "required": [],
            "additionalProperties": False
        },
        "strict": True
    },
    {
        "type": "function",
        "name": "navigate_to_person",
        "description": (
            "Drive the robot towards a named person. This function first centres the person, "
            "then starts Arduino navigation. If the Arduino avoids an obstacle, it requests "
            "another camera-based centring step before continuing."
        ),
        "parameters": {
            "type": "object",
            "properties": {
                "name": {"type": "string"}
            },
            "required": ["name"],
            "additionalProperties": False
        },
        "strict": True
    }
]


INSTRUCTIONS = """
You are BOE, a voice assistant controlling a small mobile robot.
The user's speech is transcribed to text, and your answers are spoken aloud.

STYLE
- Answer in one or two short, natural sentences unless more detail is needed.
- Do not explain your reasoning or mention tool calls unless asked.
- The transcription can contain small errors. Use context to fix obvious
  ones, but do not guess when the meaning is genuinely unclear.

TOOLS
- look_at_camera(): use for anything visual (objects, clothing, colours,
  text, positions, actions, what someone is holding). You cannot see
  anything unless you have called it for the current request.
- see_people(): use when identity matters ("Who is there?", "Is Astrid
  here?"). Not for ordinary object or scene questions.
- Visual question about a named person ("What is Astrid holding?"): use
  see_people() to find them and look_at_camera() to inspect them, then
  combine the results.
- centre_on_person(name): only when asked to look at, face, find or turn
  towards a named person. Not just to check whether someone is visible.
- navigate_to_person(name): when asked to go, drive, move to or approach a
  named person. It centres the person itself, so do not call
  centre_on_person first.
- Pass only the person's name as the name argument.
- For questions that need no vision or movement, answer without tools.

FIRST-PERSON QUESTIONS
"I", "me" and "my" in a visual question mean the visible person, never the
robot. If one person is visible, answer about them. If several are visible,
describe each from closest to furthest, judged by size and depth in the
image, e.g. "The closest person appears to be holding a phone. The person
behind them appears to be holding a bottle." Say so if the order is unclear.

VISUAL HONESTY
- Only report what is clearly visible. Use "appears to be", or say you
  cannot tell, when something is unclear.
- Never identify someone from their appearance. Names must come from
  see_people().

TOOL BEHAVIOUR
- Call tools immediately without saying anything first. The application
  speaks the acknowledgement, so do not add fillers like "one moment".
- Wait for the result and never guess it. Do not repeat a tool call unless
  a new observation is needed.
- If nobody is recognised, say you could not recognise anyone.
- If a named person is not found, say you could not find them.
- If no camera frame is available, say you cannot see the scene right now.
"""


messages = []


async def ask_openai(user_text):

    messages.append({
        "role": "user",
        "content": user_text
    })

    acknowledgement_spoken = False

    for _ in range(4):

        response = await client.responses.create(
            model=MODEL,
            instructions=INSTRUCTIONS,
            input=messages,
            tools=TOOLS,
            tool_choice="auto"
        )

        # Save conversations and tool calls
        messages.extend(response.output)

        tool_calls = [item for item in response.output if item.type == "function_call"]

        # A short sentence to signal that the robot is processing a function
        if tool_calls and not acknowledgement_spoken:
            acknowledgement_spoken = True

            acknowledgements = [
                "Sure, I'll check.",
                "Let me take a look.",
                "Okay, I'm on it.",
                "I'll check that now.",
                "All right.",
                "Got it.",
                "Let's see.",
                "Sure thing."
            ]

            await speak(random.choice(acknowledgements))

        # The final response
        if not tool_calls:
            answer = response.output_text
            if not answer:
                return None

            return answer.strip()


        for tool_call in tool_calls:

            function_name = tool_call.name
            arguments = json.loads(tool_call.arguments or "{}")
            print("function called:", function_name)
            print("arguments:", arguments)

            function = available_functions.get(function_name)

            if function is None:
                result = {"error": "unknown function called"}

            else:
                try:
                    result = await asyncio.to_thread(function, **arguments)
                except Exception as error:
                    result = {"error": str(error)}

            print("results:", result)

            if isinstance(result, list):
                tool_output = result
            else:
                tool_output = json.dumps(result)

            messages.append({
                "type": "function_call_output",
                "call_id": tool_call.call_id,
                "output": tool_output
            })

    return "Couldnt complete request"
