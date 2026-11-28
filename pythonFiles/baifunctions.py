import time
import base64

from aesp32sense import (get_latest_frame, get_current_people_data, recognise_frame, get_latest_frame_bytes)
from arduinoreq import (move_left, move_right, navigate)


#---------------------------------------------
#centre a named person in the image
def center_person(user_text):
    print("center_person started")

    tries = 0
    FRAMETHRESHOLD = 25
    TURN_SECONDS_PER_PIXEL = 0.0017 #seconds turned per pixel
    SEARCH_TURN_SECONDS = 0.5 #when the person isnt visible


    while tries < 10:
        frame = get_latest_frame()

        if frame is None:
            print("waiting on first frame")
            time.sleep(0.1)
            tries += 1
            continue

        print(f"Forsøk {tries + 1}")
        people_in_frame = recognise_frame(frame)
        found = False

        for person in people_in_frame:
            name = person["name"]
            if name.lower() in user_text.lower():
                found = True

                x1, y1, x2, y2 = person["bbox"]

                center_x = (x1 + x2) // 2 #centre of person's face
                frame_center_x = frame.shape[1] // 2 #centre of entire image

                error = center_x - frame_center_x
                print("error:", error, "pixels")

                if abs(error) <= FRAMETHRESHOLD:
                    print("Person is centered")
                    return True

                turn_seconds = min(abs(error) * TURN_SECONDS_PER_PIXEL, 1.5) #Converts pixel error to movement duration

                if error < -FRAMETHRESHOLD:
                    print("person is to the left. Rotating left for", turn_seconds, "s")
                    success = move_left(turn_seconds)

                    if not success:
                        return False


                elif error > FRAMETHRESHOLD:

                    print("person is to the right. Rotating right for", turn_seconds, "s")

                    success = move_right(turn_seconds)

                    if not success:
                        return False
                break

        if not found:
            print("Could not find the person in the image, rotating to look.")
            success = move_right(SEARCH_TURN_SECONDS)

            if not success:
                return False

        time.sleep(2.0)
        tries += 1

    print("Could not find/centre the person after 10 attempts")
    return False


#---------------------------------------------
#returns names from the latest continuous recognition result
def recognise_person():
    print("facial recognition running")

    people = [person["name"] for person in get_current_people_data()]
    result = {"people": people}
    print("People found:", result)
    return result


#---------------------------------------------
#function used by OpenAI to approach a named person
def navigate_to_person(name):
    success = navigate(name)
    return {"person": name, "arrived": bool(success)}

#---------------------------------------------
#function used by OpenAI to get the latest camera frame in an acceptable format
def base_get_latest_frame():
    jpeg = get_latest_frame_bytes()

    if jpeg is None:
        print("No frame available")
        return None

    encoded_frame = base64.b64encode(jpeg).decode("ascii")

    return encoded_frame
